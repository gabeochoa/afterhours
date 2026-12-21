#pragma once

// Driving a real window from inside a test, for the checks no headless
// frame can make: a live resize is AppKit's tracking loop, and only a
// corner drag enters it.
//
// Opt-in, always. A test that opens a window on a shared machine or in CI
// because somebody ran the suite is a test people delete, so the windowed
// half runs only under AFTERHOURS_WINDOWED_TEST=1 and the rest of the test
// still has to pass without it.
//
// The events go through [NSApp postEvent:] from a thread, which is the
// route hanabi's resize drive measured: AppKit runs its own resize
// tracking on them, the person's cursor never moves, and no Accessibility
// grant is involved. What this does not prove is anything about the window
// server's own cursor or another process -- that is the native driver's
// job, and its test says so.
//
// A thread rather than an NSTimer because the tracking loop is the thing
// under test: a timer in common modes is coalesced inside it, so the
// driver would be the slowest part of the drag it is measuring.
// postEvent:atStart: is documented callable from any thread.

#if defined(__APPLE__) && defined(__OBJC__)

#import <AppKit/AppKit.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace macos_windowed_drive {

inline bool requested() {
  const char *e = std::getenv("AFTERHOURS_WINDOWED_TEST");
  return e && std::strcmp(e, "1") == 0;
}

inline void post_mouse(NSEventType type, NSWindow *window, NSPoint screen,
                       int number) {
  // Window base coordinates, bottom-left origin, from the frame the
  // window has now: it is growing under the drag, so the frame it started
  // with would put every later step somewhere the hand never was.
  const NSRect frame = [window frame];
  const NSPoint location =
      NSMakePoint(screen.x - frame.origin.x, screen.y - frame.origin.y);
  NSEvent *event =
      [NSEvent mouseEventWithType:type
                         location:location
                    modifierFlags:0
                        timestamp:[[NSProcessInfo processInfo] systemUptime]
                     windowNumber:[window windowNumber]
                          context:nil
                      eventNumber:number
                       clickCount:1
                         pressure:type == NSEventTypeLeftMouseUp ? 0.0f : 1.0f];
  [NSApp postEvent:event atStart:NO];
}

/// Put the window somewhere a corner drag has room, and bring it forward.
/// Call from a frame, once: before that sokol may not have made it.
inline NSWindow *place(NSWindow *window, CGFloat width, CGFloat height) {
  if (!window)
    return nil;
  const NSRect visible = [[NSScreen mainScreen] visibleFrame];
  const CGFloat x = visible.origin.x + 80;
  // NS y grows upward, so leave the room below the window that the drag
  // is about to grow into.
  const CGFloat y = NSMaxY(visible) - height - 80;
  [window setFrame:NSMakeRect(x, y, width, height) display:YES];
  [NSApp activateIgnoringOtherApps:YES];
  [window makeKeyAndOrderFront:nil];
  return window;
}

struct CornerDrag {
  std::thread driver;
  std::atomic<bool> done{false};
  std::atomic<bool> started{false};

  /// Drag the bottom-right corner by (dw, dh) points -- positive dh grows
  /// downward -- in `steps` posted drags, then rest and release.
  void start(NSWindow *window, double dw, double dh, int steps = 12,
             int step_ms = 16) {
    if (started.exchange(true) || !window)
      return;
    driver = std::thread([this, window, dw, dh, steps, step_ms] {
      // Let the window settle and become key before pressing its corner;
      // a press on a window still being placed is spent on activation.
      std::this_thread::sleep_for(std::chrono::milliseconds(250));
      @autoreleasepool {
        const NSRect frame = [window frame];
        // Three points inside the frame: the theme frame's resize zone.
        const NSPoint corner =
            NSMakePoint(NSMaxX(frame) - 3.0, NSMinY(frame) + 3.0);
        int number = 1;
        post_mouse(NSEventTypeLeftMouseDown, window, corner, number++);
        for (int step = 1; step <= steps; ++step) {
          std::this_thread::sleep_for(std::chrono::milliseconds(step_ms));
          const double f = static_cast<double>(step) / steps;
          @autoreleasepool {
            post_mouse(NSEventTypeLeftMouseDragged, window,
                       NSMakePoint(corner.x + dw * f, corner.y - dh * f),
                       number++);
          }
        }
        // Rest on the final point before releasing. The tracking loop
        // applies the last drag it processed and a mouse-up moves nothing,
        // so a final position posted once can be the step it coalesced
        // past.
        const NSPoint end = NSMakePoint(corner.x + dw, corner.y - dh);
        for (int i = 0; i < 3; ++i) {
          std::this_thread::sleep_for(std::chrono::milliseconds(step_ms));
          @autoreleasepool {
            post_mouse(NSEventTypeLeftMouseDragged, window, end, number++);
          }
        }
        post_mouse(NSEventTypeLeftMouseUp, window, end, number++);
      }
      done.store(true);
    });
  }

  void join() {
    if (driver.joinable())
      driver.join();
  }
};

} // namespace macos_windowed_drive

#endif
