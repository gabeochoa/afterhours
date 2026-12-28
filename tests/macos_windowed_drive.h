#pragma once

// Real-window test drive, opt-in only: AFTERHOURS_WINDOWED_TEST=1.
#if defined(__APPLE__) && defined(__OBJC__)

#import <AppKit/AppKit.h>

#include <atomic>
#include <chrono>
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
  // Current frame, not the starting one: the window grows during a drag.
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

inline NSWindow *place(NSWindow *window, CGFloat width, CGFloat height) {
  if (!window)
    return nil;
  const NSRect visible = [[NSScreen mainScreen] visibleFrame];
  const CGFloat x = visible.origin.x + 80;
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

  void start(NSWindow *window, double dw, double dh, int steps = 12,
             int step_ms = 16) {
    if (started.exchange(true) || !window)
      return;
    driver = std::thread([this, window, dw, dh, steps, step_ms] {
      std::this_thread::sleep_for(std::chrono::milliseconds(250));
      @autoreleasepool {
        const NSRect frame = [window frame];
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
        // Repeat the final point: tracking can coalesce a single last drag.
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
