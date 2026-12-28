// Gap #657: a pinch is a gesture, not a bare delta.
//
// The state machine is driven through the injector and the script verbs,
// which write what a monitor writes; the windowed half is that the backend
// installed a monitor at all, with no macro and no call from the app, and
// that an event posted to a real window comes back with its point.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/command_handlers.h>
#include <afterhours/src/plugins/input_system.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

#include "macos_windowed_drive.h"

using namespace afterhours;
namespace g = afterhours::graphics;
using gestures::Phase;

static int checks = 0;
static int failures = 0;
static void check(bool condition, const char *message) {
  ++checks;
  if (condition)
    return;
  ++failures;
  std::fprintf(stderr, "FAIL: %s\n", message);
}
static bool near(float a, float b) { return std::abs(a - b) < 1e-5f; }
static void next_frame() { mouse_edges::close_frame(); }
static void reset() {
  testing::input_injector::reset_all();
  testing::test_input::detail::test_mode = true;
  next_frame();
}

#if defined(__APPLE__) && defined(__OBJC__)
// What a window can prove, and what it cannot. There is no public
// constructor for a magnify event -- otherEventWithType: throws
// NSInternalInconsistencyException for one, which is how this was found --
// so no test can put fingers on a trackpad. What is checked here is the
// half that was missing in the app that filed the gap: the backend installed
// a monitor when it created the window, with no macro and no call from the
// app, in a build that never defined AFTER_HOURS_ENABLE_MACOS_GESTURES.
static void check_windowed() {
  reset();
  testing::test_input::detail::test_mode = false;
  check(gestures::gesture_availability() != gestures::Availability::Available,
        "no monitor before there is a window");
  int frames = 0;
  g::RunConfig cfg;
  cfg.width = 480;
  cfg.height = 320;
  cfg.title = "afterhours pinch test";
  cfg.target_fps = 0;
  cfg.frame = [&] {
    ++frames;
    g::begin_drawing();
    g::clear_background(ColorType{90, 50, 130, 255});
    g::end_drawing();
    if (frames < 5)
      return;
    // sapp_run never returns on macOS, so the verdict is reached here.
    std::printf("windowed: monitor installed by the backend=%d\n",
                gestures::gesture_availability() ==
                        gestures::Availability::Available
                    ? 1
                    : 0);
    check((__bridge NSWindow *)sapp_macos_get_window() != nil, "a real window");
    check(gestures::gesture_availability() == gestures::Availability::Available,
          "and a live gesture monitor nobody asked for");
    std::printf("%d/%d checks passed\n", checks - failures, checks);
    std::fflush(stdout);
    if (failures)
      std::_Exit(1);
    g::request_quit();
  };
  g::run(cfg);
}
#endif

int main() {
  // A gesture across frames, with the hand drifting.
  {
    reset();
    check(input::pinch().phase == Phase::None, "nothing before a gesture");
    next_frame();
    testing::input_injector::set_pinch_gesture(0.f, 100, 80, Phase::Began);
    testing::input_injector::set_pinch_gesture(0.20f, 112, 86, Phase::Changed);
    const auto first = input::pinch();
    check(first.phase == Phase::Changed, "the phase is the latest one");
    check(near(first.anchor_x, 100) && near(first.anchor_y, 80),
          "anchored where it began, not where the hand drifted");
    check(near(first.x, 112), "with where it is now beside it");
    check(near(first.cumulative, 0.20f) && near(first.delta, 0.20f),
          "cumulative and this frame's delta");
    check(near(input::pinch().delta, 0.20f),
          "a second reader in the frame gets the same answer");
    check(first.id != 0, "and the gesture has an identity");

    next_frame();
    testing::input_injector::set_pinch_gesture(0.15f, 130, 90, Phase::Changed);
    const auto second = input::pinch();
    check(second.id == first.id, "the same gesture");
    check(near(second.cumulative, 0.35f) && near(second.delta, 0.15f),
          "cumulative since it began, delta since last frame");
    check(near(second.scale(), 1.35f), "which is a threshold an app can write");
    check(near(second.anchor_x, 100), "still anchored at the start");

    next_frame();
    check(near(input::pinch().delta, 0.f) && input::pinch().active(),
          "a still frame is still a live gesture, not an absent one");

    next_frame();
    testing::input_injector::set_pinch_gesture(0.f, 130, 90, Phase::Cancelled);
    check(input::pinch().phase == Phase::Cancelled,
          "cancellation is its own answer, not an end");
    check(near(input::pinch().cumulative, 0.35f),
          "with what it had reached, so an app can put it back");
    next_frame();
    check(input::pinch().phase == Phase::None, "then gone");

    // The next gesture is a different one, anchored elsewhere.
    next_frame();
    testing::input_injector::set_pinch_gesture(0.1f, 400, 300, Phase::Began);
    const auto third = input::pinch();
    check(third.id != first.id && near(third.anchor_x, 400) &&
              near(third.cumulative, 0.1f),
          "a new gesture does not inherit the last one's scale");
  }

  // The old spelling still works, and does not take the gesture away.
  {
    reset();
    testing::input_injector::set_mouse_position(60, 60);
    testing::input_injector::set_pinch(0.25f);
    check(near(input::get_pinch_delta(), 0.25f), "a bare delta");
    check(near(input::get_pinch_delta(), 0.f), "once");
    check(near(input::pinch().cumulative, 0.25f),
          "while the gesture is still there to read");
    check(input::is_pinching(), "and live");
  }

  // The same monitor's other gestures.
  {
    reset();
    testing::input_injector::set_rotate_gesture(0.f, 200, 100, Phase::Began);
    testing::input_injector::set_rotate_gesture(12.f, 205, 100, Phase::Changed);
    testing::input_injector::set_smart_magnify(300, 150);
    testing::input_injector::set_swipe(-1.f, 0.f, 300, 150);
    check(near(input::rotate().cumulative, 12.f) &&
              near(input::rotate().anchor_x, 200),
          "rotate, in degrees, anchored");
    check(input::smart_magnify() && near(input::smart_magnify()->x, 300),
          "smart magnify names its point, for every reader");
    check(input::swipe() && near(input::swipe()->dx, -1.f), "and swipe");
    next_frame();
    check(!input::smart_magnify() && !input::swipe(),
          "discrete gestures do not repeat next frame");
    check(input::rotate().active(), "a live one stays live");
  }

  // Script verbs.
  {
    reset();
    testing::HandlePinchCommand handler;
    EntityCollection &coll = EntityHelper::get_default_collection();
    const auto verb = [&](const char *name, std::vector<std::string> args) {
      testing::PendingE2ECommand cmd;
      cmd.name = name;
      cmd.args = std::move(args);
      handler.for_each_with(coll.createEntity(), cmd, 0.f);
      return cmd.succeeded();
    };
    check(verb("pinch", {"0", "100", "80", "began"}), "pinch began");
    check(verb("pinch", {"0.3", "104", "82", "changed"}), "pinch changed");
    check(near(input::pinch().cumulative, 0.3f) &&
              near(input::pinch().anchor_x, 100),
          "a script can state a point and a phase");
    next_frame();
    check(verb("pinch", {"0", "104", "82", "cancelled"}), "and a cancellation");
    check(input::pinch().phase == Phase::Cancelled, "which arrives as one");
    check(!verb("pinch", {"0.1", "1", "1", "sideways"}),
          "a phase nobody has fails the command");
    next_frame();
    check(verb("smart_magnify", {"10", "20"}), "smart_magnify");
    check(verb("swipe", {"1", "0", "10", "20"}), "swipe");
    check(verb("rotate", {"5", "10", "20", "began"}), "rotate");
    check(input::smart_magnify() && input::swipe() &&
              near(input::rotate().cumulative, 5.f),
          "all three verbs land");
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
