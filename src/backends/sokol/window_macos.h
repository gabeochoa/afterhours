
#pragma once

#if defined(__APPLE__) && defined(AFTER_HOURS_USE_METAL)

#import <AppKit/AppKit.h>
#import <MetalKit/MetalKit.h>
#import <objc/runtime.h>

#include <algorithm>
#include <atomic>
#include <optional>
#include <utility>

#include "../../window_events.h"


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
// One schedule at a time. A timer booked for a frame that an input event then
// brought forward must not draw a second one when it fires, so every new
// schedule invalidates the old by number rather than by cancelling a block
// dispatch has no handle for.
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

// Draw one frame now, on the main thread. A paused MTKView still draws when
// told to, which is the whole reason pausing it is safe: events keep arriving
// through AppKit, and a request turns into this. Refused while a scheduled
// draw is already running -- the request stays pending, and the schedule the
// running callback books on its way out will pick it up.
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

// A frame was requested from some thread. Hop to the main queue rather than
// drawing inside whatever event or worker callback asked: sokol's event
// callback is midway through recording the very input the frame is for.
extern "C" void metal_frame_wake(void) {
  dispatch_async(dispatch_get_main_queue(), ^{
    afterhours::graphics::window_macos_detail::draw_scheduled_frame();
  });
}

// A pointer move needs a callback only when the link is not already
// producing them. Drawing for every move event on a running link would add a
// callback per event for admission to decline.
extern "C" void metal_frame_wake_if_paused(void) {
  dispatch_async(dispatch_get_main_queue(), ^{
    afterhours::graphics::window_macos_detail::draw_scheduled_frame(true);
  });
}

// Put the display link where the scheduler wants it. Running, for a frame due
// at a vsync rate -- a timer cannot land on a refresh and the judder shows.
// Paused with a one-shot timer, for a frame due further out than that, and
// paused with nothing booked when no frame is scheduled at all. Lowering
// preferredFramesPerSecond instead would keep the callbacks and lose the
// phase: a 10 fps link whose callbacks fall 99ms after the last frame skips
// one and draws at 199ms.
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


namespace afterhours::graphics::window_macos_detail {

inline bool &window_observer_installed() {
  static bool s = false;
  return s;
}

inline void push_window_event(window_events::Type type, NSWindow *window) {
  const NSSize size = window ? [[window contentView] bounds].size : NSZeroSize;
  window_events::push({type, static_cast<int>(size.width),
                       static_cast<int>(size.height),
                       window ? static_cast<float>([window backingScaleFactor])
                              : 0.f});
}

// Notifications are registered for every window, because sokol's does not
// exist when run() installs this, and filtered here: a panel, a colour
// picker or a second app window exposing itself is not this frame's problem.
inline NSWindow *observed_window(NSNotification *notification) {
  NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
  if (!window)
    return nil;
  id object = [notification object];
  if ([object isKindOfClass:[NSWindow class]] && object != window)
    return nil;
  return window;
}

} // namespace afterhours::graphics::window_macos_detail

// The lifecycle sokol does not forward. Its delegate reports resize,
// miniaturize and key status; exposure, occlusion, backing properties, screen
// changes and app activation had no path to the app at all, so a consumer that
// idled wrote this observer itself and turned the notifications into wake
// bits. Pushing is enough here: window_events::push requests the frame, and
// the wake handler draws it out of a paused display link.
extern "C" void metal_install_window_observer(void) {
  using namespace afterhours::graphics::window_macos_detail;
  using afterhours::window_events::Type;
  if (window_observer_installed())
    return;
  window_observer_installed() = true;
  NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
  auto observe = [&](NSNotificationName name, Type type) {
    [center addObserverForName:name
                        object:nil
                         queue:[NSOperationQueue mainQueue]
                    usingBlock:^(NSNotification *notification) {
                      if (NSWindow *window = observed_window(notification))
                        push_window_event(type, window);
                    }];
  };
  observe(NSWindowDidExposeNotification, Type::Exposed);
  observe(NSWindowDidChangeScreenNotification, Type::Exposed);
  observe(NSWindowDidChangeBackingPropertiesNotification, Type::ScaleChanged);
  observe(NSApplicationDidBecomeActiveNotification, Type::Activated);
  observe(NSApplicationDidResignActiveNotification, Type::Deactivated);
  // Occlusion is a state, not a pair of notifications, and it is the one that
  // says a retained frame is covered rather than merely unfocused.
  [center addObserverForName:NSWindowDidChangeOcclusionStateNotification
                      object:nil
                       queue:[NSOperationQueue mainQueue]
                  usingBlock:^(NSNotification *notification) {
                    NSWindow *window = observed_window(notification);
                    if (!window)
                      return;
                    const bool visible =
                        ([window occlusionState] &
                         NSWindowOcclusionStateVisible) != 0;
                    push_window_event(visible ? Type::Revealed
                                              : Type::Occluded,
                                      window);
                  }];
}

#endif
