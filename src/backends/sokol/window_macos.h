
#pragma once

#if defined(__APPLE__) && defined(AFTER_HOURS_USE_METAL)

#import <AppKit/AppKit.h>
#import <MetalKit/MetalKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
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

// Whole sequence or none: skipping waitUntilScheduled wedges the drag on
// sokol's in-flight semaphore. _sg.mtl.cmd_buffer is private; this header
// only reaches the SOKOL_IMPL TU, and it breaks at compile time if moved.
struct Transaction {
  bool active = false;
  id<MTLCommandBuffer> command_buffer = nil;
  int count = 0, waits = 0;
};
inline Transaction &transaction() {
  static Transaction s;
  return s;
}

inline bool transaction_enabled() {
  const char *e = std::getenv("AFTERHOURS_LIVE_RESIZE_TRANSACTION");
  for (const char *off : {"0", "false", "no", "off"})
    if (e && std::strcmp(e, off) == 0)
      return false; // the planted control
  return true;
}

inline CAMetalLayer *metal_layer(NSWindow *window) {
  CALayer *layer = [[window contentView] layer];
  return [layer isKindOfClass:[CAMetalLayer class]] ? (CAMetalLayer *)layer
                                                     : nil;
}

} // namespace afterhours::graphics::window_macos_detail

extern "C" void metal_live_resize_frame_begin(void) {
  using namespace afterhours::graphics::window_macos_detail;
  if (!_sapp.valid) // sapp_macos_get_window asserts, it doesn't answer nil
    return;
  NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
  if (!window)
    return;
  CAMetalLayer *layer = metal_layer(window);
  if (!layer)
    return;
  if (!transaction_enabled() || ![window inLiveResize]) {
    if (layer.presentsWithTransaction)
      layer.presentsWithTransaction = NO;
    return;
  }
  if (transaction().active)
    return;
  if (!layer.presentsWithTransaction)
    layer.presentsWithTransaction = YES;
  [CATransaction begin];
  transaction().active = true;
  transaction().command_buffer = nil;
}

extern "C" void metal_live_resize_frame_capture(void) {
  using namespace afterhours::graphics::window_macos_detail;
  if (transaction().active)
    transaction().command_buffer = _sg.mtl.cmd_buffer;
}

extern "C" void metal_live_resize_frame_end(void) {
  using namespace afterhours::graphics::window_macos_detail;
  if (!transaction().active)
    return;
  transaction().active = false;
  if (transaction().command_buffer != nil) {
    [transaction().command_buffer waitUntilScheduled];
    ++transaction().waits;
  }
  transaction().command_buffer = nil;
  [CATransaction commit];
  ++transaction().count;
}

extern "C" bool metal_live_resize_transaction_enabled(void) {
  return afterhours::graphics::window_macos_detail::transaction_enabled();
}
extern "C" bool metal_live_resize_transaction_active(void) {
  return afterhours::graphics::window_macos_detail::transaction().active;
}
extern "C" int metal_live_resize_transaction_count(void) {
  return afterhours::graphics::window_macos_detail::transaction().count;
}
extern "C" int metal_live_resize_transaction_wait_count(void) {
  return afterhours::graphics::window_macos_detail::transaction().waits;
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

#endif
