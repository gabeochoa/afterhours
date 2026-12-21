// sokol_drive_frame_test.cpp
// graphics::drive_one_frame(): one app frame from a run-loop mode the
// display link doesn't service, which is what keeps an app painting while
// an NSMenu tracks.
//
// Two halves, because CI has no window and a test that needs one would
// either hang or quietly prove nothing:
//
//   * Headless (always): the refusal is honest, a driven callback is
//     admitted whatever cadence would have said, and a frame can't run
//     inside a frame. Those are the rules that break silently -- a driven
//     tick dropped by the fps cap looks exactly like a slow timer.
//   * Windowed (AFTERHOURS_WINDOWED_TEST=1): a real NSMenu, a real timer
//     in NSRunLoopCommonModes, real frames counted and pixels read back
//     while AppKit tracks. Opt-in because it puts a window and a menu on
//     somebody's screen; bounded by a watchdog either way.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/plugins/input_system.h>

#include <cstdio>
#include <cstdlib>
#include <string>

#if defined(__APPLE__) && defined(SOKOL_METAL)
#import <AppKit/AppKit.h>
#include <csignal>
#include <unistd.h>
#endif

namespace g = afterhours::graphics;
namespace md = afterhours::graphics::metal_detail;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static int frames_run = 0;

static void headless_rules() {
  stm_setup();
  frames_run = 0;
  md::g_frame_fn = [] { ++frames_run; };

  md::g_headless = true;
  md::g_initialized = true;
  check(g::drive_one_frame() == g::DriveFrameResult::NoWindow,
        "headless drive_one_frame says NoWindow");
  check(frames_run == 0, "and runs no frame behind the caller's back");
  md::g_headless = false;
  md::g_initialized = false;
  check(g::drive_one_frame() == g::DriveFrameResult::NoWindow,
        "before init it says NoWindow too");

  // Cadence. A 60 Hz tracking timer under a 60 fps cap loses about half
  // its ticks to the cap, and an on-demand app loses all of them because
  // nothing requested a frame. A driven callback is admitted either way:
  // whoever scheduled the timer already chose the rate.
  md::g_cadence.configure(afterhours::frame_loop::Mode::Continuous, 60);
  md::g_on_demand = false;
  md::g_target_fps = 60;
  md::sokol_frame_cb();
  const int capped = frames_run;
  for (int i = 0; i < 8; ++i) {
    md::g_drive_frame_pending = true;
    md::sokol_frame_cb();
  }
  check(frames_run == capped + 8,
        "every driven callback runs under an fps cap that admits none of them");

  md::g_on_demand = true;
  afterhours::frame_loop::consume_frame_request();
  md::sokol_frame_cb();
  const int idle = frames_run;
  check(idle == capped + 8, "control: an idle on-demand callback runs nothing");
  md::g_drive_frame_pending = true;
  md::sokol_frame_cb();
  check(frames_run == idle + 1, "a driven callback runs an on-demand app's frame");
  check(!md::g_drive_frame_pending, "the mark doesn't outlive its callback");

  // A frame can't run inside a frame. A window zoom animates in a nested
  // run loop and its resize notifications ask for a synchronous draw,
  // which lands back here with a pass already open.
  int nested = -1;
  g::DriveFrameResult inside = g::DriveFrameResult::Ran;
  md::g_on_demand = false;
  md::g_target_fps = 0;
  md::g_initialized = true;
  md::g_frame_fn = [&] {
    ++frames_run;
    const int before = frames_run;
    md::g_drive_frame_pending = true;
    md::sokol_frame_cb();
    md::g_drive_frame_pending = false;
    nested = frames_run - before;
    inside = g::drive_one_frame();
  };
  const int before_outer = frames_run;
  md::sokol_frame_cb();
  check(frames_run == before_outer + 1, "the outer frame ran once");
  check(nested == 0, "and the nested callback ran nothing");
  check(inside == g::DriveFrameResult::AlreadyInFrame,
        "drive_one_frame inside a frame says AlreadyInFrame");
  check(!md::g_in_frame_callback, "the in-frame mark clears");

  // The consumed release, backend half: sokol never saw the right-up, so
  // its button state is the stuck one.
  auto &s = md::input_state();
  s.mouse_down[1] = true;
  s.mouse_pressed[1] = true;
  s.mouse_released[1] = false;
  check(afterhours::input::report_externally_consumed_mouse_release(1),
        "a stuck backend button reports the release");
  check(!s.mouse_down[1] && !s.mouse_pressed[1] && s.mouse_released[1],
        "down and press clear, one release edge stands");
  check(!afterhours::input::report_externally_consumed_mouse_release(1),
        "reporting it again invents nothing");
  check(!afterhours::input::report_externally_consumed_mouse_release(99),
        "an out-of-range button reports nothing");

  // Sokol's char queue is the one that outlives a frame, so it's the one
  // that would replay Escape into a field when the menu closes.
  md::push_char('x');
  md::push_char('y');
  s.key_pressed[65] = true;
  afterhours::input::drain_keyboard();
  check(md::pop_char() == 0, "draining empties sokol's char queue");
  check(!s.key_pressed[65], "and its key edges");

  md::g_frame_fn = nullptr;
  md::g_initialized = false;
  md::g_target_fps = 0;
}

#if defined(__APPLE__) && defined(SOKOL_METAL)
namespace {
int windowed_frames = 0;
int tracking_frames = 0;
int driven_ran = 0;
int green_while_tracking = -1;
int green_before = -1;
bool tracking = false;
bool menu_done = false;
bool rt_ready = false;
g::RenderTextureType rt;

// A bar that grows with the tracking frame count, so a pixel read back
// mid-menu says which frame painted it rather than merely that something
// did.
void paint() {
  afterhours::draw_rectangle(RectangleType{0, 0, 480, 320},
                             afterhours::Color{24, 26, 34, 255});
  const float w = 20.f + static_cast<float>(tracking_frames) * 10.f;
  afterhours::draw_rectangle(RectangleType{40, 80, w, 40},
                             afterhours::Color{80, 200, 120, 255});
}
int green_at(int x, int y) {
  const auto cap = afterhours::capture_render_texture_rgba(rt);
  if (!cap) return -1;
  return cap->pixels[(static_cast<size_t>(y) * 480 + x) * 4 + 1];
}
} // namespace

static void windowed_menu() {
  // A menu that never closes must not wedge the run. The timer cancels it
  // after 24 ticks; this is for the case where the timer never fires.
  alarm(20);
  g::RunConfig cfg;
  cfg.width = 480;
  cfg.height = 320;
  cfg.title = "afterhours drive_one_frame test";
  cfg.target_fps = 60;
  cfg.frame = [] {
    ++windowed_frames;
    if (tracking) ++tracking_frames;
    if (!rt_ready) {
      rt = afterhours::load_render_texture(480, 320);
      rt_ready = true;
    }
    afterhours::begin_texture_mode(rt);
    paint();
    afterhours::end_texture_mode();
    g::begin_drawing();
    afterhours::draw_render_texture(rt, 0, 0, afterhours::Color{255, 255, 255, 255});
    g::end_drawing();
    if (tracking && tracking_frames == 12)
      green_while_tracking = green_at(160, 100); // bar reaches 180 by now
    if (windowed_frames == 8 && !menu_done) {
      menu_done = true;
      green_before = green_at(160, 100);
      // Never inside a frame: the nested loop starts on the next turn.
      dispatch_async(dispatch_get_main_queue(), ^{
        NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
        check(window != nil && [window isVisible], "a real window is up");
        NSMenu *menu = [[NSMenu alloc] initWithTitle:@""];
        for (NSString *title in @[@"Open", @"Rename", @"Delete"])
          [menu addItemWithTitle:title action:nil keyEquivalent:@""];
        __block int ticks = 0;
        tracking = true;
        NSTimer *timer = [NSTimer
            timerWithTimeInterval:1.0 / 60
                          repeats:YES
                            block:^(NSTimer *t) {
                              ++ticks;
                              if (g::drive_one_frame() == g::DriveFrameResult::Ran)
                                ++driven_ran;
                              if (ticks >= 24) {
                                [menu cancelTracking];
                                [t invalidate];
                              }
                            }];
        [[NSRunLoop currentRunLoop] addTimer:timer forMode:NSRunLoopCommonModes];
        [menu popUpMenuPositioningItem:nil
                            atLocation:NSMakePoint(120, 180)
                                inView:[window contentView]];
        tracking = false;
        printf("  windowed: %d tracking frames, %d driven ticks ran, pixels %d -> %d\n",
               tracking_frames, driven_ran, green_before, green_while_tracking);
        g::request_quit();
      });
    }
    if (windowed_frames > 900)
      g::request_quit();
  };
  // [NSApp run] never returns on macOS, so g::run() doesn't either.
  // Assertions after it are dead code that looks like a test, which is
  // how this one first shipped: the checking belongs in cleanup, which
  // applicationWillTerminate calls, and it sets the exit code there.
  cfg.cleanup = [] {
  alarm(0);
  check(tracking_frames >= 12, "frames kept running while AppKit tracked the menu");
  check(driven_ran >= 12, "drive_one_frame reported Ran for them");
  check(green_before >= 0 && green_before < 100,
        "control: the bar hadn't reached the sampled pixel before the menu");
  check(green_while_tracking > 150,
        "the UI painted a later frame underneath the open menu");
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  fflush(stdout);
  _exit(checks_passed == checks_run ? 0 : 1);
  };
  g::run(cfg);
}
#endif

int main() {
  headless_rules();
#if defined(__APPLE__) && defined(SOKOL_METAL)
  if (const char *v = std::getenv("AFTERHOURS_WINDOWED_TEST"); v && v[0] == '1')
    windowed_menu();
  else
    printf("  SKIP windowed menu: set AFTERHOURS_WINDOWED_TEST=1 (it puts a "
           "window on screen)\n");
#endif
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
