// Gap #626: the same-step live-resize draw can be turned off, so a
// consumer's resize gate can plant its negative control.
//
// The switch itself is checked here without a window. The half that matters
// -- a real corner drag drawing on the step, and the same drag drawing
// nothing with the switch off -- is opt-in, because it opens a window:
//
//   AFTERHOURS_WINDOWED_TEST=1 ./sokol_live_resize_switch_test
//   AFTERHOURS_WINDOWED_TEST=1 AFTERHOURS_LIVE_RESIZE_SYNC_DRAW=0 \
//       ./sokol_live_resize_switch_test
//
// Two processes, because sokol runs one window per process and because that
// is how a gate runs its two arms. Each arm asserts its own counts, so the
// off arm cannot pass on a drag that never happened: suppressed steps are
// counted only once a step would otherwise have drawn.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif
// The window code installs under AFTER_HOURS_USE_METAL, which is how the
// consumer this gap came from builds; USE_SOKOL alone gets no same-step
// draw to switch off.
#ifndef AFTER_HOURS_USE_METAL
#define AFTER_HOURS_USE_METAL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/live_resize.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>

#include "macos_windowed_drive.h"

namespace g = afterhours::graphics;
namespace lr = afterhours::live_resize;

extern "C" int metal_live_resize_draw_count(void);
extern "C" int metal_live_resize_draw_suppressed_count(void);
extern "C" bool metal_live_resize_sync_draw_enabled(void);

static int checks = 0;
static int failures = 0;
static void check(bool condition, const char *message) {
  ++checks;
  if (condition)
    return;
  ++failures;
  std::fprintf(stderr, "FAIL: %s\n", message);
}

static void check_switch() {
  // Whatever the caller launched us with is restored at the end: the
  // windowed half below is one of the two arms and reads it.
  const char *launched = std::getenv(lr::kSyncDrawEnv);
  const std::string saved = launched ? launched : "";
  const bool had = launched != nullptr;

  unsetenv(lr::kSyncDrawEnv);
  lr::set_sync_draw_enabled(true);
  check(lr::sync_draw_enabled(), "on by default, as it was before the switch");
  check(!lr::sync_draw_env_override(), "no environment, no opinion");
  lr::set_sync_draw_enabled(false);
  check(!lr::sync_draw_enabled(), "the app's own setting turns it off");
  check(!lr::sync_draw_configured(), "and says so");

  // The environment beats the app in both directions, because a gate
  // driving a shipped binary cannot reconfigure it.
  setenv(lr::kSyncDrawEnv, "1", 1);
  check(lr::sync_draw_enabled(), "environment 1 beats a configured off");
  lr::set_sync_draw_enabled(true);
  setenv(lr::kSyncDrawEnv, "0", 1);
  check(!lr::sync_draw_enabled(), "environment 0 beats a configured on");
  check(lr::sync_draw_configured(),
        "without rewriting what the app configured");
  check(lr::sync_draw_env_override() == std::optional<bool>(false),
        "a gate can read back that its spelling landed");

  for (const char *off : {"false", "FALSE", "no", "off", " 0 "}) {
    setenv(lr::kSyncDrawEnv, off, 1);
    check(!lr::sync_draw_enabled(), "every off spelling is off");
  }
  lr::set_sync_draw_enabled(false);
  for (const char *on : {"true", "True", "yes", "on", "1"}) {
    setenv(lr::kSyncDrawEnv, on, 1);
    check(lr::sync_draw_enabled(), "every on spelling is on");
  }
  // A typo is not a setting. Guessing at it would give a gate a green arm
  // it believes is red, which is the failure this switch exists to avoid.
  for (const char *junk : {"", "maybe", "2", "disabled", "offf"}) {
    setenv(lr::kSyncDrawEnv, junk, 1);
    check(!lr::sync_draw_env_override(), "unreadable values have no opinion");
    check(!lr::sync_draw_enabled(), "so the app's setting stands");
  }

  // Read on every ask, not cached: a harness that sets it after launch
  // still gets the arm it asked for.
  setenv(lr::kSyncDrawEnv, "1", 1);
  check(lr::sync_draw_enabled(), "moving it after launch is seen");

  check(g::RunConfig{}.live_resize_sync_draw,
        "RunConfig defaults to the draw the library already made");
  check(lr::sync_draw_count() == 0 && lr::sync_draw_suppressed_count() == 0,
        "asking the switch counts as neither a draw nor a suppression");
  check(metal_live_resize_draw_count() == lr::sync_draw_count() &&
            metal_live_resize_draw_suppressed_count() ==
                lr::sync_draw_suppressed_count() &&
            metal_live_resize_sync_draw_enabled() == lr::sync_draw_enabled(),
        "the C spellings hanabi already reads agree with the header");

  lr::set_sync_draw_enabled(true);
  if (had)
    setenv(lr::kSyncDrawEnv, saved.c_str(), 1);
  else
    unsetenv(lr::kSyncDrawEnv);
}

#if defined(__APPLE__) && defined(__OBJC__)
static void check_windowed() {
  namespace drive = macos_windowed_drive;
  const bool expect_draws = lr::sync_draw_enabled();
  drive::CornerDrag drag;
  int frames = 0;
  int frames_after_drag = 0;
  NSSize start_size = NSZeroSize;
  NSSize end_size = NSZeroSize;
  bool saw_live_resize = false;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(20);

  // sapp_run never returns on macOS -- it terminates the app -- so the
  // verdict is reached inside a frame, printed, and a failure exits
  // nonzero on the spot rather than being carried out of a call that
  // does not come back.
  auto finish = [&] {
    std::printf("windowed arm %s: frames=%d content %.0fx%.0f -> %.0fx%.0f "
                "live=%d sync_draws=%d suppressed=%d\n",
                expect_draws ? "on" : "off", frames, start_size.width,
                start_size.height, end_size.width, end_size.height,
                saw_live_resize ? 1 : 0, lr::sync_draw_count(),
                lr::sync_draw_suppressed_count());
    check(end_size.width > start_size.width + 60 &&
              end_size.height > start_size.height + 40,
          "the corner drag really resized the window");
    if (expect_draws) {
      check(lr::sync_draw_count() > 0, "live steps drew on the step");
      check(lr::sync_draw_suppressed_count() == 0,
            "and none were turned away");
    } else {
      check(lr::sync_draw_count() == 0,
            "no same-step draw with the switch off");
      check(lr::sync_draw_suppressed_count() > 0,
            "and real live steps were turned away, so this arm is a "
            "control and not an absent drag");
    }
    std::printf("%d/%d checks passed\n", checks - failures, checks);
    std::fflush(stdout);
    if (failures)
      std::_Exit(1);
  };

  g::RunConfig cfg;
  cfg.width = 480;
  cfg.height = 320;
  cfg.title = "afterhours live resize switch test";
  cfg.target_fps = 0; // every callback is a frame; cadence is not on trial
  cfg.frame = [&] {
    ++frames;
    NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
    if (window && [window inLiveResize])
      saw_live_resize = true;
    if (window && frames == 3) {
      drive::place(window, 480, 360);
      start_size = [[window contentView] frame].size;
      drag.start(window, 120, 80);
    }
    if (window)
      end_size = [[window contentView] frame].size;
    g::begin_drawing();
    g::clear_background(ColorType{30, 90, 160, 255});
    g::end_drawing();
    if (drag.done.load())
      ++frames_after_drag;
    if (frames_after_drag > 10 ||
        std::chrono::steady_clock::now() > deadline) {
      finish();
      g::request_quit();
    }
  };
  g::run(cfg);
}
#endif

int main() {
  check_switch();
#if defined(__APPLE__) && defined(__OBJC__)
  if (macos_windowed_drive::requested())
    check_windowed();
  else
    std::printf("windowed half skipped: set AFTERHOURS_WINDOWED_TEST=1\n");
#endif
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
