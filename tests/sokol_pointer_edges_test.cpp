// Gaps #655 and #637: pointer transitions as a queue, at their own points.
//
// Driven through sokol's real event callback into the real UI pointer,
// because the bug was between those two: the callback recorded a flag and
// a position separately, and the pointer read a level. A queue tested on
// its own would pass a version no backend pushed to.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/command_handlers.h>
#include <afterhours/src/plugins/ui/mouse_pointer.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

#include "macos_windowed_drive.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;
static void check(bool condition, const char *message) {
  ++checks;
  if (condition)
    return;
  ++failures;
  std::fprintf(stderr, "FAIL: %s\n", message);
}

static void reset() {
  pointer::clear_all();
  g::metal_detail::input_state() = {};
  testing::input_injector::reset_all();
  testing::test_input::detail::test_mode = false;
  frame_loop::consume_frame_request();
}

static void event(sapp_event_type type, int button, float x, float y,
                  std::uint32_t modifiers = 0) {
  sapp_event ev{};
  ev.type = type;
  ev.mouse_button = static_cast<sapp_mousebutton>(button);
  ev.mouse_x = x;
  ev.mouse_y = y;
  ev.modifiers = modifiers;
  g::metal_detail::sokol_event_cb(&ev);
}
static void down(int button, float x, float y, std::uint32_t mods = 0) {
  event(SAPP_EVENTTYPE_MOUSE_DOWN, button, x, y, mods);
}
static void up(int button, float x, float y, std::uint32_t mods = 0) {
  event(SAPP_EVENTTYPE_MOUSE_UP, button, x, y, mods);
}
static void move(float x, float y) {
  event(SAPP_EVENTTYPE_MOUSE_MOVE, 0, x, y);
}

#if defined(__APPLE__) && defined(__OBJC__)
// The same thing through AppKit: a press and a release posted to a real
// window, with the hand somewhere else by the time a frame runs. Opt-in,
// because it opens a window.
static void check_windowed() {
  namespace drive = macos_windowed_drive;
  reset();
  ui::MousePointerState mouse;
  int frames = 0;
  int frames_after_release = 0;
  bool sent = false;
  std::optional<std::pair<float, float>> pressed_at;
  std::optional<std::pair<float, float>> released_at;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(20);

  g::RunConfig cfg;
  cfg.width = 480;
  cfg.height = 320;
  cfg.title = "afterhours pointer edges test";
  cfg.target_fps = 0;
  cfg.frame = [&] {
    ++frames;
    NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
    if (window && frames == 3 && !sent) {
      sent = true;
      drive::place(window, 480, 360);
      const NSRect frame = [window frame];
      const CGFloat content_h = [[window contentView] frame].size.height;
      // Screen points for 100,80 and 320,220 down from the content's
      // top-left: NS y grows upward from the window's bottom.
      const NSPoint press =
          NSMakePoint(frame.origin.x + 100, frame.origin.y + content_h - 80);
      const NSPoint release =
          NSMakePoint(frame.origin.x + 320, frame.origin.y + content_h - 220);
      std::thread([window, press, release] {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        @autoreleasepool {
          drive::post_mouse(NSEventTypeLeftMouseDown, window, press, 1);
          drive::post_mouse(NSEventTypeLeftMouseDragged, window, release, 2);
          drive::post_mouse(NSEventTypeLeftMouseUp, window, release, 3);
        }
      }).detach();
    }
    mouse.update(1.f / 60.f, -1);
    if (mouse.just_pressed)
      pressed_at = {{mouse.pos.x, mouse.pos.y}};
    if (mouse.just_released)
      released_at = {{mouse.pos.x, mouse.pos.y}};
    g::begin_drawing();
    g::clear_background(ColorType{50, 60, 140, 255});
    g::end_drawing();
    if (released_at)
      ++frames_after_release;
    if (frames_after_release > 5 ||
        std::chrono::steady_clock::now() > deadline) {
      // sapp_run never returns on macOS, so the verdict is reached here.
      std::printf("windowed: press %s release %s\n",
                  pressed_at ? "seen" : "missing",
                  released_at ? "seen" : "missing");
      if (pressed_at)
        std::printf("  press at %.0f,%.0f release at %.0f,%.0f\n",
                    pressed_at->first, pressed_at->second,
                    released_at ? released_at->first : -1.f,
                    released_at ? released_at->second : -1.f);
      check(pressed_at && std::abs(pressed_at->first - 100) < 3 &&
                std::abs(pressed_at->second - 80) < 3,
            "a real press presents where AppKit said it happened");
      check(released_at && std::abs(released_at->first - 320) < 3 &&
                std::abs(released_at->second - 220) < 3,
            "and its release where that happened");
      std::printf("%d/%d checks passed\n", checks - failures, checks);
      std::fflush(stdout);
      if (failures)
        std::_Exit(1);
      g::request_quit();
    }
  };
  g::run(cfg);
}
#endif

int main() {
  // A press during a slow frame, the hand long gone by the time a frame
  // runs. This is the tab drag that dragged air.
  {
    reset();
    ui::MousePointerState mouse;
    down(0, 100, 50, SAPP_MODIFIER_SHIFT);
    move(430, 310);
    check(input::pointer_edges().size() == 1,
          "looking at the queue does not take the click away");
    check(input::pointer_edges().size() == 1, "however often you look");
    mouse.update(1.f / 60.f, -1);
    check(mouse.just_pressed && mouse.left_down, "the press presents");
    check(mouse.pos.x == 100 && mouse.pos.y == 50,
          "where it happened, not where the hand ended up");
    check(mouse.presented_edge &&
              mouse.presented_edge->modifiers == input::KeyChord::MOD_SHIFT,
          "with the modifiers the event carried");
    check(mouse.presented_edge && mouse.presented_edge->time_s > 0.0,
          "and when it arrived");
    // The next frame reads the live pointer, which is what makes the same
    // gesture a drag rather than a click at a stale point.
    mouse.update(1.f / 60.f, -1);
    check(mouse.pos.x == 430 && mouse.left_down && mouse.press_moved,
          "then the live pointer, and it is a drag");
    check(!mouse.just_pressed, "with no second press");
    up(0, 430, 310);
    mouse.update(1.f / 60.f, -1);
    check(mouse.just_released && mouse.click_count == 0,
          "a drag released far away is not a click");
  }

  // #637: a tap that starts and ends between rendered frames.
  {
    reset();
    ui::MousePointerState mouse;
    down(0, 80, 40);
    up(0, 80, 40);
    check(!g::metal_detail::input_state().mouse_down[0],
          "the level never reads down, which was the whole bug");
    mouse.update(1.f / 60.f, 7);
    check(mouse.just_pressed && mouse.left_down && !mouse.just_released,
          "one transition in the first frame");
    check(frame_loop::frame_requested(),
          "and a frame asked for, so on demand does not strand the release");
    mouse.update(1.f / 60.f, 7);
    check(mouse.just_released && !mouse.left_down, "the release in the next");
    check(mouse.click_count == 1, "and it counts as the click it was");
    mouse.update(1.f / 60.f, 7);
    check(!mouse.just_pressed && !mouse.just_released, "then nothing");
  }

  // Two taps in one slow frame are two clicks, four frames of them.
  {
    reset();
    ui::MousePointerState mouse;
    down(0, 10, 10);
    up(0, 10, 10);
    down(0, 10, 10);
    up(0, 10, 10);
    int presses = 0, releases = 0;
    for (int frame = 0; frame < 6; ++frame) {
      mouse.update(1.f / 60.f, 3);
      presses += mouse.just_pressed ? 1 : 0;
      releases += mouse.just_released ? 1 : 0;
      check(!(mouse.just_pressed && mouse.just_released),
            "never both edges in one frame");
    }
    check(presses == 2 && releases == 2, "both taps delivered whole");
    check(mouse.click_count == 2, "and read as a double click");
  }

  // A gesture that travelled between frames: no held frame saw it move.
  {
    reset();
    ui::MousePointerState mouse;
    down(0, 100, 100);
    up(0, 300, 100);
    mouse.update(1.f / 60.f, 7);
    mouse.update(1.f / 60.f, 7);
    check(mouse.just_released && mouse.pos.x == 300,
          "the release presents at its own point");
    check(mouse.click_count == 0,
          "and judges its own distance, so it is not a click");
  }

  // Buttons are independent, and the left edge owns the point.
  {
    reset();
    ui::MousePointerState mouse;
    down(1, 500, 500);
    down(0, 100, 100);
    down(2, 200, 200);
    mouse.update(1.f / 60.f, -1);
    check(mouse.just_pressed && mouse.right_just_pressed &&
              mouse.middle_just_pressed,
          "one transition per button in the same frame");
    check(mouse.pos.x == 100, "at the left button's point");
  }

  // Nothing queued: the live levels, as a backend with no event queue and
  // an injected click both need.
  {
    reset();
    ui::MousePointerState mouse;
    g::metal_detail::input_state().mouse_down[0] = true;
    g::metal_detail::input_state().mouse_x = 42;
    g::metal_detail::input_state().mouse_y = 24;
    mouse.update(1.f / 60.f, -1);
    check(mouse.just_pressed && mouse.pos.x == 42, "levels still work");
    g::metal_detail::input_state().mouse_down[0] = false;
    mouse.update(1.f / 60.f, -1);
    check(mouse.just_released, "including a release nobody queued");
  }

  // Scroll carries its point, and expires with its frame.
  {
    reset();
    sapp_event ev{};
    ev.type = SAPP_EVENTTYPE_MOUSE_SCROLL;
    ev.mouse_x = 10;
    ev.mouse_y = 20;
    ev.scroll_x = 0;
    ev.scroll_y = -3;
    ev.scroll_precise = true;
    g::metal_detail::sokol_event_cb(&ev);
    move(500, 400);
    const auto scrolls = input::scroll_events();
    check(scrolls.size() == 1 && scrolls[0].x == 10 && scrolls[0].y == 20,
          "the wheel is where it started, not where the pointer went");
    check(scrolls[0].dy == -3 && scrolls[0].precise, "with its delta and kind");
    check(g::MetalPlatformAPI::get_mouse_wheel_move() == -3,
          "and the accumulated delta beside it is unchanged");
    g::metal_detail::input_begin_frame();
    check(input::scroll_events().empty(), "scroll does not outlive its frame");
    down(0, 1, 1);
    g::metal_detail::input_begin_frame();
    check(input::pointer_edges().size() == 1, "a transition does");
  }

  // The bound is counted, not silent.
  {
    reset();
    const auto before = pointer::dropped_edges();
    for (std::size_t i = 0; i < pointer::kMaxQueuedEdges + 5; ++i)
      pointer::push_edge({.button = 0, .down = i % 2 == 0});
    check(pointer::pending_edges().size() == pointer::kMaxQueuedEdges,
          "the queue is bounded");
    check(pointer::dropped_edges() == before + 5, "and says what it dropped");
    check(input::take_pointer_edges().size() == pointer::kMaxQueuedEdges,
          "an app with no UI can take them all");
    check(input::pointer_edges().empty(), "which drains it");
  }

  // Injector parity, through the script verb.
  {
    reset();
    testing::test_input::detail::test_mode = true;
    testing::PendingE2ECommand cmd;
    cmd.name = "pointer_tap";
    cmd.args = {"left", "120", "60", "121", "61"};
    testing::HandlePointerEdgeCommand handler;
    EntityCollection &coll = EntityHelper::get_default_collection();
    handler.for_each_with(coll.createEntity(), cmd, 0.f);
    check(cmd.is_consumed() && cmd.succeeded(), "pointer_tap is a verb");
    ui::MousePointerState mouse;
    mouse.update(1.f / 60.f, 5);
    check(mouse.just_pressed && mouse.pos.x == 120,
          "a script can state a tap between frames");
    mouse.update(1.f / 60.f, 5);
    check(mouse.just_released && mouse.click_count == 1, "and it clicks");

    testing::PendingE2ECommand bad;
    bad.name = "pointer_edge";
    bad.args = {"fourth", "down", "1", "1"};
    handler.for_each_with(coll.createEntity(), bad, 0.f);
    check(!bad.succeeded(), "a button nobody has fails the command");

    testing::input_injector::set_mouse_position(30, 30);
    testing::input_injector::set_mouse_wheel(0, -2);
    testing::input_injector::set_mouse_position(600, 600);
    const auto scrolls = input::scroll_events();
    check(scrolls.size() == 1 && scrolls[0].x == 30,
          "an injected wheel keeps the point it was injected over");
  }

#if defined(__APPLE__) && defined(__OBJC__)
  if (macos_windowed_drive::requested())
    check_windowed();
  else
    std::printf("windowed half skipped: set AFTERHOURS_WINDOWED_TEST=1\n");
#endif
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
