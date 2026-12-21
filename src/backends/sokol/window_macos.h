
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


// ── Presenting a live-resize frame with the window's transaction ──
//
// Drawing inside windowDidResize: makes the layout exact and the picture
// still lags. AppKit moves the frame in its own Core Animation transaction
// while Metal presents asynchronously a refresh or two later -- hanabi
// measured 23 ms p50 from drawable to screen on a real corner drag, 55 of
// 56 presented drawables showing a size the window had already left, with
// the viewport, the UI resolution and every panel card exact on every live
// frame. Anchored old content fills the difference, which is why it reads
// as layout lag rather than as a blank band.
//
// So while the window is in a live resize the layer presents with the
// transaction, and the frame runs Apple's sequence whole: begin the
// transaction before taking a drawable, draw, let sokol present the
// drawable and commit its command buffer, wait until that buffer is
// scheduled, then commit the transaction. Every part matters. The flag
// alone, and the sequence without waitUntilScheduled, both wedged hanabi's
// drag in one-second stalls on sokol's in-flight semaphore, because no
// command buffer completes until a transaction nobody commits does. The
// first frame after the resize restores asynchronous presentation and its
// pipelining before it takes a drawable, so no ordinary frame pays for
// this.
//
// The command buffer is sokol's private field, read here because this
// header is only ever included from the SOKOL_IMPL translation unit and
// neither sokol nor afterhours exposes it. That is the brittle part, and
// it breaks at compile time if sokol moves the field, which is the right
// failure. It is also the whole reason the sequence lives in the library:
// an app doing this from public API cannot reach the buffer at all.
//
// AFTERHOURS_LIVE_RESIZE_TRANSACTION=0 is the planted control hanabi's
// gate ran with (HANABI_RESIZE_NO_TRANSACTION). Moving the sequence
// upstream without it would take the negative control away again.

inline bool &transaction_active() {
  static bool s = false;
  return s;
}
inline id<MTLCommandBuffer> &transaction_command_buffer() {
  static id<MTLCommandBuffer> s = nil;
  return s;
}
inline int &transaction_count() {
  static int s = 0;
  return s;
}
inline int &transaction_wait_count() {
  static int s = 0;
  return s;
}

inline bool transaction_enabled() {
  const char *e = std::getenv("AFTERHOURS_LIVE_RESIZE_TRANSACTION");
  if (!e)
    return true;
  return std::strcmp(e, "0") != 0 && std::strcmp(e, "false") != 0 &&
         std::strcmp(e, "no") != 0 && std::strcmp(e, "off") != 0;
}

inline CAMetalLayer *metal_layer(NSWindow *window) {
  CALayer *layer = [[window contentView] layer];
  return [layer isKindOfClass:[CAMetalLayer class]] ? (CAMetalLayer *)layer
                                                     : nil;
}

} // namespace afterhours::graphics::window_macos_detail

// Before the swapchain is asked for a drawable. A frame that is not in a
// live resize only puts asynchronous presentation back, if a resize left
// it off.
extern "C" void metal_live_resize_frame_begin(void) {
  using namespace afterhours::graphics::window_macos_detail;
  // sapp_macos_get_window asserts rather than answering nil, and a
  // headless or pre-window frame reaches begin_drawing too.
  if (!_sapp.valid)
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
  // One transaction covers a frame however many times it opens the
  // swapchain; the end below is what closes it.
  if (transaction_active())
    return;
  if (!layer.presentsWithTransaction)
    layer.presentsWithTransaction = YES;
  [CATransaction begin];
  transaction_active() = true;
  transaction_command_buffer() = nil;
}

// Before sg_commit(), while sokol still holds the frame's command buffer.
extern "C" void metal_live_resize_frame_capture(void) {
  using namespace afterhours::graphics::window_macos_detail;
  if (transaction_active())
    transaction_command_buffer() = _sg.mtl.cmd_buffer;
}

// After sg_commit(): sokol has presented the drawable and committed.
extern "C" void metal_live_resize_frame_end(void) {
  using namespace afterhours::graphics::window_macos_detail;
  if (!transaction_active())
    return;
  transaction_active() = false;
  if (transaction_command_buffer() != nil) {
    [transaction_command_buffer() waitUntilScheduled];
    ++transaction_wait_count();
  }
  transaction_command_buffer() = nil;
  [CATransaction commit];
  ++transaction_count();
}

extern "C" bool metal_live_resize_transaction_enabled(void) {
  return afterhours::graphics::window_macos_detail::transaction_enabled();
}
extern "C" bool metal_live_resize_transaction_active(void) {
  return afterhours::graphics::window_macos_detail::transaction_active();
}
// Completed sequences, and how many of them had a command buffer to wait
// on. They differ only if a frame opened a transaction and committed
// sokol's buffer somewhere else before end_drawing, which is worth being
// able to see rather than rounding up to "it ran".
extern "C" int metal_live_resize_transaction_count(void) {
  return afterhours::graphics::window_macos_detail::transaction_count();
}
extern "C" int metal_live_resize_transaction_wait_count(void) {
  return afterhours::graphics::window_macos_detail::transaction_wait_count();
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
