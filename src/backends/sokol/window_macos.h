
#pragma once

#if defined(__APPLE__) && defined(AFTER_HOURS_USE_METAL)

#import <AppKit/AppKit.h>
#import <MetalKit/MetalKit.h>
#import <objc/runtime.h>

#include <algorithm>
#include <atomic>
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
// New schedule invalidates old timer by generation.
inline std::atomic<int> &frame_schedule_generation() {
  static std::atomic<int> s = 0;
  return s;
}
inline bool &drawing_scheduled_frame() {
  static bool s = false;
  return s;
}

inline MTKView *metal_view() {
  NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
  if (!window)
    return nil;
  NSView *content = [window contentView];
  return [content isKindOfClass:[MTKView class]] ? (MTKView *)content : nil;
}

// Paused MTKView draws when told; refused re-entrantly, request stays.
inline void draw_scheduled_frame(bool only_if_paused = false) {
  if (drawing_scheduled_frame() || drawing_for_resize())
    return;
  MTKView *view = metal_view();
  if (!view || !_sapp.valid || (only_if_paused && !view.paused))
    return;
  drawing_scheduled_frame() = true;
  [view draw];
  drawing_scheduled_frame() = false;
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

// Main queue: event callback may be mid-recording this input.
extern "C" void metal_frame_wake(void) {
  dispatch_async(dispatch_get_main_queue(), ^{
    afterhours::graphics::window_macos_detail::draw_scheduled_frame();
  });
}

extern "C" void metal_frame_wake_if_paused(void) {
  dispatch_async(dispatch_get_main_queue(), ^{
    afterhours::graphics::window_macos_detail::draw_scheduled_frame(true);
  });
}

// Link for vsync, paused+timer beyond, paused alone if nothing due.
// Lowering FPS would lose phase.
extern "C" void metal_frame_schedule(double seconds_until_next,
                                     bool pause_link) {
  using namespace afterhours::graphics::window_macos_detail;
  const int generation = ++frame_schedule_generation();
  dispatch_async(dispatch_get_main_queue(), ^{
    if (generation != frame_schedule_generation())
      return;
    MTKView *view = metal_view();
    if (!view)
      return;
    view.paused = pause_link ? YES : NO;
    if (!pause_link || seconds_until_next < 0.0)
      return;
    dispatch_after(
        dispatch_time(DISPATCH_TIME_NOW,
                      static_cast<int64_t>(seconds_until_next * 1e9)),
        dispatch_get_main_queue(), ^{
          if (generation == frame_schedule_generation())
            draw_scheduled_frame();
        });
  });
}

extern "C" bool metal_display_link_paused(void) {
  MTKView *view = afterhours::graphics::window_macos_detail::metal_view();
  return view && view.paused;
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

#endif
