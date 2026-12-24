
#pragma once

#if defined(__APPLE__) && defined(AFTER_HOURS_USE_METAL)

#import <AppKit/AppKit.h>
#import <MetalKit/MetalKit.h>
#import <QuartzCore/CAMetalLayer.h>
#include "metal_census_bridge.h"
#import <objc/runtime.h>

#include <algorithm>
#include <optional>
#include <utility>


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

inline int &configured_drawable_count() {
  static int s = 0;
  return s;
}
inline bool &third_drawable_during_live_resize() {
  static bool s = true;
  return s;
}
inline bool &drawable_observers_installed() {
  static bool s = false;
  return s;
}

// The layer's count right now, 0 where there is no window to ask. Asking the
// layer is free; asking it for a drawable is not, which is why the census
// takes this and the last frame's textures rather than looking for itself.
inline int current_drawable_count() {
  if (!_sapp.valid)
    return 0;
  NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
  CALayer *layer = window ? [window contentView].layer : nil;
  if (![layer isKindOfClass:[CAMetalLayer class]])
    return 0;
  return static_cast<int>(((CAMetalLayer *)layer).maximumDrawableCount);
}

inline void apply_drawable_count(NSWindow *window, bool live_resize) {
  if (!window)
    return;
  const int count = metal_drawable_count_policy(
      configured_drawable_count(), live_resize,
      third_drawable_during_live_resize());
  if (count == 0)
    return;
  CALayer *layer = [window contentView].layer;
  if ([layer isKindOfClass:[CAMetalLayer class]])
    ((CAMetalLayer *)layer).maximumDrawableCount =
        static_cast<NSUInteger>(count);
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
  // The will-start observer should already have done this. Doing it again
  // here costs a property write and covers a drag whose notification this
  // process installed its observers too late to hear.
  apply_drawable_count(window, true);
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

extern "C" int metal_drawable_count_policy(int configured, bool live_resize,
                                           bool third_during_live_resize) {
  // metal_set_drawable_policy validates, so an unusable count here means a
  // caller asking the policy directly. Answering 0 keeps it away from a
  // property that throws outside [2, 3].
  if (configured != 2 && configured != 3)
    return 0;
  return live_resize && third_during_live_resize ? 3 : configured;
}

extern "C" void metal_set_drawable_policy(int configured,
                                          bool third_during_live_resize) {
  using namespace afterhours::graphics::window_macos_detail;
  configured_drawable_count() =
      configured == 2 || configured == 3 ? configured : 0;
  third_drawable_during_live_resize() = third_during_live_resize;
  if (configured_drawable_count() == 0 || drawable_observers_installed())
    return;
  drawable_observers_installed() = true;
  // The tokens are kept for the life of the process, as the early-draw
  // observers in capture_impl.h are: dropping one unregisters it.
  static id will_start = nil;
  static id did_end = nil;
  // AppKit sends will-start before the window's size first changes and
  // did-end after it last did, which is exactly the span the third drawable
  // is worth holding for: a drag applies sizes faster than two drawables
  // come back from the compositor, so the window paints some of them late.
  will_start = [[NSNotificationCenter defaultCenter]
      addObserverForName:NSWindowWillStartLiveResizeNotification
                  object:nil
                   queue:nil
              usingBlock:^(NSNotification *note) {
                apply_drawable_count((NSWindow *)note.object, true);
              }];
  did_end = [[NSNotificationCenter defaultCenter]
      addObserverForName:NSWindowDidEndLiveResizeNotification
                  object:nil
                   queue:nil
              usingBlock:^(NSNotification *note) {
                apply_drawable_count((NSWindow *)note.object, false);
              }];
}

#endif
