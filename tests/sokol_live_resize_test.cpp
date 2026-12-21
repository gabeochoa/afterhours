// sokol_live_resize_test.cpp
// The drag itself: real NSEvents through AppKit's tracking loop, with the
// display link ticking underneath.
//
// Opt-in (AFTERHOURS_WINDOWED_TEST=1) because it puts a window on
// somebody's screen and drags it, and bounded by a watchdog either way.
// Headless it checks the refusal and stops, which is what CI gets.
//
// The assertions are the ones a programmatic resize can't pass:
// WillStart/DidEnd fired, AppKit applied many sizes rather than one, and
// the backend drew for them. It doesn't pin the settled size exactly --
// the loop sizes from the last drag it processed, so the drag I measured
// landed 5-23 points short of its target depending on where the bursts
// fell. A gate that demanded the target would be flaky for reasons that
// have nothing to do with the app.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/plugins/e2e_testing/command_handlers.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

namespace g = afterhours::graphics;
using namespace afterhours::testing;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static int frames = 0;
static bool started = false, finished = false;
static PendingE2ECommand cmd;
static afterhours::Entity *ent = nullptr;

int main() {
  check(live_resize::unavailable_reason(true).find("headless") !=
            std::string::npos,
        "a headless run says why it can't drag");
  if (const char *v = std::getenv("AFTERHOURS_WINDOWED_TEST");
      !v || v[0] != '1') {
    printf("  SKIP windowed drag: set AFTERHOURS_WINDOWED_TEST=1 (it puts a "
           "window on screen and drags it)\n");
    printf("\n%d/%d checks passed\n", checks_passed, checks_run);
    return checks_passed == checks_run ? 0 : 1;
  }

  alarm(25); // a drag AppKit never ends must not wedge the run
  ent = &afterhours::EntityHelper::createEntity();
  g::RunConfig cfg;
  cfg.width = 640;
  cfg.height = 420;
  cfg.title = "afterhours live_resize_drag test";
  cfg.target_fps = 60;
  cfg.frame = [] {
    ++frames;
    g::begin_drawing();
    afterhours::draw_rectangle(
        RectangleType{0, 0, static_cast<float>(g::get_screen_width()),
                      static_cast<float>(g::get_screen_height())},
        afterhours::Color{30, 32, 42, 255});
    g::end_drawing();
    if (frames == 10 && !started) {
      started = true;
      cmd.name = "live_resize_drag";
      cmd.args = {"240", "140", "24", "12"};
    }
    if (started && !finished) {
      HandleLiveResizeDragCommand handler;
      handler.for_each_with(*ent, cmd, 0.016f);
      if (cmd.is_consumed()) {
        finished = true;
        g::request_quit();
      }
    }
    if (frames > 1200)
      g::request_quit();
  };
  // [NSApp run] never returns on macOS, so g::run() doesn't either and
  // anything after it is dead code that looks like an assertion. The
  // checking happens in cleanup, which applicationWillTerminate calls,
  // and the exit code is set there.
  cfg.cleanup = [] {
  alarm(0);
  const auto &r = live_resize::last();
  printf("  %s (started=%d ended=%d, %d app frames)\n", r.summary().c_str(),
         r.started, r.ended, frames);
  for (const auto &s : r.steps)
    printf("    %dx%d draws=%d\n", s.width, s.height, s.draws);
  check(cmd.succeeded(),
        "the command succeeded: " + cmd.error_message);
  check(r.started && r.ended,
        "WillStart and DidEnd fired, so this was the tracking loop");
  check(r.steps.size() >= 12,
        "AppKit applied many sizes, not one setFrame:");
  check(r.draws() >= static_cast<int>(r.steps.size()) - 2,
        "the backend drew for nearly every size");
  check(r.sizes_skipped() <= 2, "and skipped almost none of them");
  check(r.end_width > r.start_width + 150 &&
            r.end_height > r.start_height + 80,
        "the window really grew toward the target");
  bool monotonic = true;
  for (std::size_t i = 1; i < r.steps.size(); ++i)
    monotonic = monotonic && r.steps[i].width >= r.steps[i - 1].width - 2;
  check(monotonic, "the sizes walk toward the target rather than jumping");

  // The expectations a script would write next, against this real record.
  HandleExpectLiveResizeCommand expect;
  PendingE2ECommand steps_cmd;
  steps_cmd.name = "expect_live_resize_steps";
  steps_cmd.args = {">=", "12"};
  expect.for_each_with(*ent, steps_cmd, 0.f);
  check(steps_cmd.succeeded(), "expect_live_resize_steps >= 12 passes");

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  fflush(stdout);
  _exit(checks_passed == checks_run ? 0 : 1);
  };
  g::run(cfg);
  return 1; // unreachable on macOS; a platform where run() returns fails loudly
}
