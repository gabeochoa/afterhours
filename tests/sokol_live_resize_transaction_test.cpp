// Gap #635: a live-resize frame presents with the window's transaction.
//
// Nothing here can be checked headless except the control switch and that
// the sequence is a no-op with no window, because the thing on trial is
// AppKit's tracking loop, a CAMetalLayer and sokol's command buffer. So
// the real half is opt-in and opens a window:
//
//   AFTERHOURS_WINDOWED_TEST=1 ./sokol_live_resize_transaction_test
//   AFTERHOURS_WINDOWED_TEST=1 AFTERHOURS_LIVE_RESIZE_TRANSACTION=0 \
//       ./sokol_live_resize_transaction_test
//
// The second arm is the planted control. Each arm drags the real corner
// and asserts what the layer was doing while it did: transaction
// presentation on every live frame and a completed sequence with a command
// buffer waited on for each, asynchronous again once the drag is over --
// or, in the control, none of that on the same drag.
//
// It does not re-measure the presented-size lag the gap was filed about.
// That measurement needs a drawable timeline and a quiet display -- a
// presented handler's arrival on a busy shared rig is not when the
// drawable reached the screen -- and hanabi's resize gate already makes
// it, now with the same planted control this test's second arm uses. What
// is asserted here is the sequence itself, whole, on every live frame,
// and that the drag does not wedge.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif
// The same-step draw installs under AFTER_HOURS_USE_METAL, which is how
// the consumer this gap came from builds.
#ifndef AFTER_HOURS_USE_METAL
#define AFTER_HOURS_USE_METAL
#endif

#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "macos_windowed_drive.h"
#if defined(__APPLE__) && defined(__OBJC__)
#import <QuartzCore/QuartzCore.h>
#endif

namespace g = afterhours::graphics;

extern "C" void metal_live_resize_frame_begin(void);
extern "C" void metal_live_resize_frame_capture(void);
extern "C" void metal_live_resize_frame_end(void);
extern "C" bool metal_live_resize_transaction_enabled(void);
extern "C" bool metal_live_resize_transaction_active(void);
extern "C" int metal_live_resize_transaction_count(void);
extern "C" int metal_live_resize_transaction_wait_count(void);
extern "C" int metal_live_resize_draw_count(void);

static int checks = 0;
static int failures = 0;
static void check(bool condition, const char *message) {
  ++checks;
  if (condition)
    return;
  ++failures;
  std::fprintf(stderr, "FAIL: %s\n", message);
}

static void check_without_a_window() {
  const char *launched = std::getenv("AFTERHOURS_LIVE_RESIZE_TRANSACTION");
  const std::string saved = launched ? launched : "";
  const bool had = launched != nullptr;

  unsetenv("AFTERHOURS_LIVE_RESIZE_TRANSACTION");
  check(metal_live_resize_transaction_enabled(), "on unless turned off");
  for (const char *off : {"0", "false", "no", "off"}) {
    setenv("AFTERHOURS_LIVE_RESIZE_TRANSACTION", off, 1);
    check(!metal_live_resize_transaction_enabled(),
          "the planted control can be planted");
  }
  setenv("AFTERHOURS_LIVE_RESIZE_TRANSACTION", "1", 1);
  check(metal_live_resize_transaction_enabled(), "and taken back out");

  // Headless and pre-window frames go through begin_drawing too.
  metal_live_resize_frame_begin();
  metal_live_resize_frame_capture();
  metal_live_resize_frame_end();
  check(!metal_live_resize_transaction_active(),
        "no window, no transaction left open");
  check(metal_live_resize_transaction_count() == 0 &&
            metal_live_resize_transaction_wait_count() == 0,
        "and nothing counted as a sequence that ran");

  if (had)
    setenv("AFTERHOURS_LIVE_RESIZE_TRANSACTION", saved.c_str(), 1);
  else
    unsetenv("AFTERHOURS_LIVE_RESIZE_TRANSACTION");
}

#if defined(__APPLE__) && defined(__OBJC__)
static void check_windowed() {
  namespace drive = macos_windowed_drive;
  const bool expect_transaction = metal_live_resize_transaction_enabled();
  drive::CornerDrag drag;
  int frames = 0;
  int frames_after_drag = 0;
  int live_frames = 0;
  int live_frames_with_transaction = 0;
  int live_frames_presenting_with_transaction = 0;
  bool flag_after_drag = false;
  NSSize start_size = NSZeroSize;
  NSSize end_size = NSZeroSize;
  const auto started = std::chrono::steady_clock::now();
  const auto deadline = started + std::chrono::seconds(20);

  // sapp_run never returns on macOS, so the verdict is reached in a frame.
  auto finish = [&] {
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                      started)
            .count();
    std::printf(
        "windowed arm %s: frames=%d live=%d content %.0fx%.0f -> %.0fx%.0f "
        "sync_draws=%d transactions=%d waits=%d live_with_tx=%d "
        "live_presenting_tx=%d flag_after=%d in %.2fs\n",
        expect_transaction ? "transaction" : "control", frames, live_frames,
        start_size.width, start_size.height, end_size.width, end_size.height,
        metal_live_resize_draw_count(), metal_live_resize_transaction_count(),
        metal_live_resize_transaction_wait_count(),
        live_frames_with_transaction,
        live_frames_presenting_with_transaction, flag_after_drag ? 1 : 0,
        seconds);
    check(end_size.width > start_size.width + 60 &&
              end_size.height > start_size.height + 40,
          "the corner drag really resized the window");
    check(live_frames > 0, "frames ran inside the live resize");
    check(!metal_live_resize_transaction_active(),
          "no transaction left open at the end");
    check(!flag_after_drag,
          "asynchronous presentation is back once the drag is over");
    if (expect_transaction) {
      check(live_frames_with_transaction == live_frames,
            "every live frame drew inside a transaction");
      check(live_frames_presenting_with_transaction == live_frames,
            "with the layer presenting with it");
      check(metal_live_resize_transaction_count() == live_frames,
            "and every sequence was completed, not just opened");
      check(metal_live_resize_transaction_wait_count() == live_frames,
            "each one waiting until its command buffer was scheduled -- "
            "the step whose absence wedges the drag");
    } else {
      check(metal_live_resize_transaction_count() == 0 &&
                live_frames_with_transaction == 0 &&
                live_frames_presenting_with_transaction == 0,
            "the control arm runs the same drag with no transaction at all");
    }
    // The wedge this sequence is careful about is one-second stalls on
    // sokol's in-flight semaphore; a drag that took this long is that bug,
    // not a slow machine.
    check(seconds < 10.0, "the drag did not wedge");
    std::printf("%d/%d checks passed\n", checks - failures, checks);
    std::fflush(stdout);
    if (failures)
      std::_Exit(1);
  };

  g::RunConfig cfg;
  cfg.width = 480;
  cfg.height = 320;
  cfg.title = "afterhours live resize transaction test";
  cfg.target_fps = 0;
  // On demand, as the app this was measured in runs: a frame per resize
  // step, not a continuous flood of frames at sizes nobody is waiting
  // for. The lag number means nothing if most live frames are redraws of
  // a step already drawn.
  cfg.frame_mode = afterhours::frame_loop::Mode::OnDemand;
  cfg.frame = [&] {
    ++frames;
    NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
    if (window && frames == 3) {
      drive::place(window, 480, 360);
      start_size = [[window contentView] frame].size;
      // 10 pt a step, the drag the gap was measured on.
      drag.start(window, 300, 180, 30, 8);
      // The mouse-up is consumed by AppKit's tracking loop, so nothing
      // asks for the frame that would notice the drag is over. Ask from
      // outside it, once it is.
      std::thread([&drag] {
        while (!drag.done.load())
          std::this_thread::sleep_for(std::chrono::milliseconds(10));
        for (int i = 0; i < 200; ++i) {
          afterhours::frame_loop::request_frame();
          std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
      }).detach();
    }
    if (window)
      end_size = [[window contentView] frame].size;
    // Keep frames coming until the drag is under way, and again once it
    // is over; during it, the resize events are what ask.
    if (!drag.started.load() || drag.done.load())
      afterhours::frame_loop::request_frame();
    const bool live = window && [window inLiveResize];

    g::begin_drawing();
    if (live) {
      ++live_frames;
      if (metal_live_resize_transaction_active())
        ++live_frames_with_transaction;
      CALayer *layer = [[window contentView] layer];
      if ([layer isKindOfClass:[CAMetalLayer class]] &&
          [(CAMetalLayer *)layer presentsWithTransaction])
        ++live_frames_presenting_with_transaction;
    }
    g::clear_background(ColorType{160, 70, 30, 255});
    g::end_drawing();

    if (drag.done.load()) {
      ++frames_after_drag;
      CALayer *layer = window ? [[window contentView] layer] : nil;
      flag_after_drag = [layer isKindOfClass:[CAMetalLayer class]] &&
                        [(CAMetalLayer *)layer presentsWithTransaction];
    }
    // Frames enough for the first post-drag frame to restore the flag.
    if (frames_after_drag > 40 ||
        std::chrono::steady_clock::now() > deadline) {
      finish();
      g::request_quit();
    }
  };
  g::run(cfg);
}
#endif

int main() {
  check_without_a_window();
#if defined(__APPLE__) && defined(__OBJC__)
  if (macos_windowed_drive::requested())
    check_windowed();
  else
    std::printf("windowed half skipped: set AFTERHOURS_WINDOWED_TEST=1\n");
#endif
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
