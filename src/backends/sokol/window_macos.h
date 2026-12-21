
#pragma once

#if defined(__APPLE__) && defined(AFTER_HOURS_USE_METAL)

#import <AppKit/AppKit.h>
#import <MetalKit/MetalKit.h>
#import <objc/runtime.h>

#include <algorithm>
#include <cstdlib>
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

// ── The canvas takes the first press ──
//
// Nothing answered acceptsFirstMouse:, sokol's view included, so AppKit's
// default stood: a press on an inactive window activates it and goes no
// further. A reader who came back from another app and went straight for a
// tab dragged nothing, however carefully they aimed, and the second
// attempt worked -- the shape of bug people blame on themselves. It hides
// from tests, since a scripted run is active throughout; hanabi found it
// only once real drags ran against a real window at real cadence, and
// fixed it with one method in a category on a view class it does not own.
//
// The method is put on sokol's view class at run() and reads the setting
// each time AppKit asks, so the config is the answer rather than the fact
// of installation. If the class already carries its own -- an app category
// that has not been deleted yet, or sokol growing one -- its implementation
// is replaced, because a config field an existing category silently wins
// over is not a config field. Only the view's own method list is looked at:
// NSView's default is what is being overridden, not edited.

inline bool &accepts_first_mouse_setting() {
  static bool s = true;
  return s;
}
inline bool &accepts_first_mouse_installed() {
  static bool s = false;
  return s;
}

inline BOOL accepts_first_mouse(id, SEL, NSEvent *) {
  return accepts_first_mouse_setting() ? YES : NO;
}

inline Method own_method(Class cls, SEL selector) {
  unsigned int count = 0;
  Method *methods = class_copyMethodList(cls, &count);
  Method found = nullptr;
  for (unsigned int i = 0; i < count; ++i)
    if (method_getName(methods[i]) == selector)
      found = methods[i];
  free(methods);
  return found;
}

} // namespace afterhours::graphics::window_macos_detail

extern "C" void metal_set_accepts_first_mouse(bool accepts) {
  using namespace afterhours::graphics::window_macos_detail;
  accepts_first_mouse_setting() = accepts;
  if (accepts_first_mouse_installed())
    return;
  Class view = [_sapp_macos_view class];
  const SEL selector = @selector(acceptsFirstMouse:);
  const IMP implementation = reinterpret_cast<IMP>(accepts_first_mouse);
  if (Method own = own_method(view, selector)) {
    method_setImplementation(own, implementation);
    accepts_first_mouse_installed() = true;
    return;
  }
  // NSView's own encoding, so BOOL is spelled however this SDK spells it.
  Method inherited = class_getInstanceMethod([NSView class], selector);
  accepts_first_mouse_installed() =
      class_addMethod(view, selector, implementation,
                      inherited ? method_getTypeEncoding(inherited) : "c@:@");
}

extern "C" bool metal_accepts_first_mouse(void) {
  return afterhours::graphics::window_macos_detail::
      accepts_first_mouse_setting();
}
extern "C" bool metal_accepts_first_mouse_installed(void) {
  return afterhours::graphics::window_macos_detail::
      accepts_first_mouse_installed();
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
