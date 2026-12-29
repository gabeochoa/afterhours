
#pragma once

#if defined(__APPLE__) && defined(AFTER_HOURS_USE_METAL)

#import <AppKit/AppKit.h>
#import <MetalKit/MetalKit.h>
#import <objc/runtime.h>

#include <algorithm>
#include <optional>
#include <utility>

#include "../../gestures_macos.h"


namespace afterhours::graphics::window_macos_detail {

inline std::optional<std::pair<int, int>> &pending_size() {
  static std::optional<std::pair<int, int>> s;
  return s;
}
inline std::optional<std::pair<int, int>> &pending_min_size() {
  static std::optional<std::pair<int, int>> s;
  return s;
}
inline bool &apply_scheduled() {
  static bool s = false;
  return s;
}
inline bool &drawing_for_resize() {
  static bool s = false;
  return s;
}
inline int &live_resize_draw_count() {
  static int s = 0;
  return s;
}

inline void apply_pending_window_size() {
  apply_scheduled() = false;
  NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
  if (!window) {
    pending_size().reset();
    pending_min_size().reset();
    return;
  }
  if (pending_min_size()) {
    const auto [min_w, min_h] = *pending_min_size();
    pending_min_size().reset();
    window.contentMinSize = NSMakeSize(min_w, min_h);
  }
  if (!pending_size())
    return;
  auto [target_w, target_h] = *pending_size();
  pending_size().reset();

  const NSSize min_size = window.contentMinSize;
  if (min_size.width > 0)
    target_w = std::max(target_w, static_cast<int>(min_size.width));
  if (min_size.height > 0)
    target_h = std::max(target_h, static_cast<int>(min_size.height));

  NSRect frame = [window frame];
  const CGFloat title_bar =
      frame.size.height - [[window contentView] frame].size.height;
  const NSRect new_frame =
      NSMakeRect(frame.origin.x,
                 frame.origin.y - ((target_h + title_bar) - frame.size.height),
                 target_w, target_h + title_bar);

  NSView *content_view = [window contentView];
  if (content_view.layer)
    content_view.layerContentsPlacement =
        NSViewLayerContentsPlacementTopLeft;

  [window setFrame:new_frame display:NO animate:NO];
  [content_view setNeedsDisplay:YES];
}

inline void schedule_apply() {
  if (apply_scheduled())
    return;
  apply_scheduled() = true;
  dispatch_async(dispatch_get_main_queue(), ^{
    apply_pending_window_size();
  });
}

using WindowDidResizeFn = void (*)(id, SEL, NSNotification *);
inline WindowDidResizeFn &orig_window_did_resize() {
  static WindowDidResizeFn s = nullptr;
  return s;
}
inline bool &live_resize_installed() {
  static bool s = false;
  return s;
}

inline void window_did_resize_and_draw(id delegate, SEL selector,
                                       NSNotification *notification) {
  orig_window_did_resize()(delegate, selector, notification);

  NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
  if (!window)
    return;
  const bool live = [window inLiveResize] ||
                    [NSRunLoop.currentRunLoop.currentMode
                        isEqualToString:NSEventTrackingRunLoopMode];
  if (!live)
    return;
  if (!_sapp.valid || _sapp.first_frame)
    return;
  if (pending_size().has_value())
    return;

  if (drawing_for_resize())
    return;
  window.backgroundColor =
      [NSColor colorWithSRGBRed:0 green:0 blue:0 alpha:1];
  MTKView *view = (MTKView *)window.contentView;
  if (!view)
    return;
  drawing_for_resize() = true;
  [view draw];
  drawing_for_resize() = false;
  ++live_resize_draw_count();
}

}

extern "C" void metal_set_window_size(int width, int height) {
  using namespace afterhours::graphics::window_macos_detail;
  if (width <= 0 || height <= 0)
    return;
  pending_size() = {width, height};
  schedule_apply();
}

extern "C" void metal_set_window_min_size(int width, int height) {
  using namespace afterhours::graphics::window_macos_detail;
  if (width <= 0 || height <= 0)
    return;
  pending_min_size() = {width, height};
  schedule_apply();
}

extern "C" bool metal_window_resize_pending(void) {
  using namespace afterhours::graphics::window_macos_detail;
  return pending_size().has_value() || pending_min_size().has_value();
}

extern "C" int metal_live_resize_draw_count(void) {
  return afterhours::graphics::window_macos_detail::live_resize_draw_count();
}

extern "C" void metal_install_live_resize_draw(void) {
  using namespace afterhours::graphics::window_macos_detail;
  if (live_resize_installed())
    return;
  live_resize_installed() = true;
  Method resize = class_getInstanceMethod([_sapp_macos_window_delegate class],
                                          @selector(windowDidResize:));
  if (!resize)
    return;
  orig_window_did_resize() = reinterpret_cast<WindowDidResizeFn>(
      method_getImplementation(resize));
  method_setImplementation(
      resize, reinterpret_cast<IMP>(window_did_resize_and_draw));
}

// ── Trackpad gestures, installed by the backend ──
//
// Here rather than behind a macro because this translation unit is already
// Objective-C++ and already linked against AppKit: a Metal app should not
// have to discover an opt-in, add -fblocks, and call something at startup to
// be told a person pinched. A local monitor, handing every event back, so
// sokol's view and anything else in the responder chain still see them.
//
// The anchor is the event's own location converted into the content view's
// top-left logical space -- not the pointer's position when a frame reads
// it, which is the whole gap.
extern "C" void metal_install_gesture_monitor(void) {
  static id monitor = nil;
  if (monitor)
    return;
  using namespace afterhours::gestures;
  const NSEventMask mask = NSEventMaskMagnify | NSEventMaskRotate |
                           NSEventMaskSmartMagnify | NSEventMaskSwipe;
  monitor = [NSEvent
      addLocalMonitorForEventsMatchingMask:mask
                                   handler:^NSEvent *(NSEvent *event) {
                                     if (event.phase & NSEventPhaseMayBegin)
                                       return event;
                                     const Phase phase =
                                         (event.phase & NSEventPhaseCancelled)
                                             ? Phase::Cancelled
                                         : (event.phase & NSEventPhaseEnded)
                                             ? Phase::Ended
                                         : (event.phase & NSEventPhaseBegan)
                                             ? Phase::Began
                                             : Phase::Changed;
                                     NSWindow *window = event.window;
                                     const NSPoint at = event.locationInWindow;
                                     float x = (float)at.x, y = (float)at.y;
                                     long number = 0;
                                     if (window) {
                                       number = window.windowNumber;
                                       const NSRect content =
                                           window.contentView.frame;
                                       x = (float)(at.x - content.origin.x);
                                       y = (float)(content.size.height -
                                                   (at.y - content.origin.y));
                                     }
                                     switch (event.type) {
                                     case NSEventTypeMagnify:
                                       detail::note_pinch(
                                           phase, (float)event.magnification,
                                           x, y, number);
                                       break;
                                     case NSEventTypeRotate:
                                       detail::note_rotate(phase, event.rotation,
                                                           x, y, number);
                                       break;
                                     case NSEventTypeSmartMagnify:
                                       detail::note_smart_magnify(
                                           {x, y, number, false});
                                       break;
                                     case NSEventTypeSwipe:
                                       detail::note_swipe({(float)event.deltaX,
                                                           (float)event.deltaY,
                                                           x, y, number, false});
                                       break;
                                     default:
                                       break;
                                     }
                                     return event;
                                   }];
  if (monitor)
    afterhours::gestures::detail::mark_monitor_installed();
}

#endif
