
#pragma once

#if defined(__APPLE__) && defined(AFTER_HOURS_USE_METAL)

#import <AppKit/AppKit.h>
#import <MetalKit/MetalKit.h>
#import <objc/runtime.h>

#include <algorithm>
#include <mutex>
#include <optional>
#include <vector>
#include <unistd.h>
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


namespace afterhours::graphics::window_macos_detail {

// ---------------------------------------------------------------------------
// A scripted LIVE resize (see plugins/e2e_testing/live_resize.h for why).
//
// Public AppKit only: +[NSEvent mouseEventWithType:...] and
// -[NSApplication postEvent:atStart:], plus the three documented
// notifications. Nothing private, no Accessibility grant, and no
// setFrame: anywhere -- if the theme frame doesn't take the press, no
// WillStart fires and the command fails saying so.

struct LiveDrag {
  std::mutex mu;
  bool running = false;
  bool started = false;
  bool ended = false;
  bool posting = false;
  int draws_at_start = 0;
  int draws_at_end = 0;
  int start_w = 0, start_h = 0, end_w = 0, end_h = 0;
  struct Applied { int w, h, draws; };
  std::vector<Applied> steps;
  id observers[3] = {nil, nil, nil};
};
inline LiveDrag &live_drag() {
  static LiveDrag d;
  return d;
}

inline void live_drag_post(NSWindow *window, NSEventType type, NSPoint screen,
                           int number) {
  // Window base coordinates from the CURRENT frame: the frame moves under
  // the drag, and a location computed once at the start would drift away
  // from the pointer the script asked for.
  const NSRect frame = [window frame];
  NSEvent *event = [NSEvent
      mouseEventWithType:type
                location:NSMakePoint(screen.x - frame.origin.x,
                                     screen.y - frame.origin.y)
           modifierFlags:0
               timestamp:[[NSProcessInfo processInfo] systemUptime]
            windowNumber:[window windowNumber]
                 context:nil
             eventNumber:number
              clickCount:1
                pressure:type == NSEventTypeLeftMouseUp ? 0.0f : 1.0f];
  [NSApp postEvent:event atStart:NO];
}

} // namespace afterhours::graphics::window_macos_detail

extern "C" int metal_live_resize_drag_start(int dw, int dh, int steps,
                                            int interval_ms) {
  using namespace afterhours::graphics::window_macos_detail;
  if (![NSThread isMainThread] || steps < 1)
    return 0;
  NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
  if (!window || ![window isVisible])
    return 0;
  if (!([window styleMask] & NSWindowStyleMaskResizable))
    return 0;
  LiveDrag &d = live_drag();
  {
    std::lock_guard<std::mutex> g(d.mu);
    if (d.running)
      return 0;
    for (id o : d.observers)
      if (o)
        [[NSNotificationCenter defaultCenter] removeObserver:o];
    d.observers[0] = d.observers[1] = d.observers[2] = nil;
    d.started = d.ended = false;
    d.steps.clear();
    d.running = true;
    d.posting = true;
    d.draws_at_start = d.draws_at_end = live_resize_draw_count();
    const NSSize content = [[window contentView] frame].size;
    d.start_w = d.end_w = static_cast<int>(content.width);
    d.start_h = d.end_h = static_cast<int>(content.height);
  }
  NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
  d.observers[0] = [center
      addObserverForName:NSWindowWillStartLiveResizeNotification
                  object:window
                   queue:nil
              usingBlock:^(NSNotification *) {
                LiveDrag &x = live_drag();
                std::lock_guard<std::mutex> g(x.mu);
                x.started = true;
              }];
  d.observers[1] = [center
      addObserverForName:NSWindowDidResizeNotification
                  object:window
                   queue:nil
              usingBlock:^(NSNotification *) {
                LiveDrag &x = live_drag();
                std::lock_guard<std::mutex> g(x.mu);
                if (!x.started || x.ended)
                  return; // somebody else's resize
                const NSSize content = [[window contentView] frame].size;
                const int w = static_cast<int>(content.width);
                const int h = static_cast<int>(content.height);
                // AppKit repeats a size when a drag lands where the last
                // one did. A repeat isn't a step the person saw.
                if (!x.steps.empty() && x.steps.back().w == w &&
                    x.steps.back().h == h)
                  return;
                x.steps.push_back({w, h, live_resize_draw_count()});
                x.end_w = w;
                x.end_h = h;
              }];
  d.observers[2] = [center
      addObserverForName:NSWindowDidEndLiveResizeNotification
                  object:window
                   queue:nil
              usingBlock:^(NSNotification *) {
                LiveDrag &x = live_drag();
                std::lock_guard<std::mutex> g(x.mu);
                x.ended = true;
                x.running = false;
                // The resize draw runs from the DidResize swizzle, which
                // is inside the same notification the last step came
                // from, so by here the count includes it.
                x.draws_at_end = live_resize_draw_count();
                const NSSize content = [[window contentView] frame].size;
                x.end_w = static_cast<int>(content.width);
                x.end_h = static_cast<int>(content.height);
              }];

  const NSRect frame = [window frame];
  // Three points inside the bottom-right corner: the theme frame's resize
  // zone. Outside it the press misses the window; much further in and the
  // content view takes it instead.
  const NSPoint corner = NSMakePoint(NSMaxX(frame) - 3.0, NSMinY(frame) + 3.0);
  const int interval = interval_ms > 0 ? interval_ms : 12;
  // The press goes out now, on the main thread, so it's queued before any
  // drag. The drags need pacing, and the main thread is about to be inside
  // AppKit's tracking loop, so they come from somewhere else.
  // postEvent:atStart: is documented as callable from any thread.
  live_drag_post(window, NSEventTypeLeftMouseDown, corner, 5001);
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
    int number = 5001;
    for (int i = 1; i <= steps; ++i) {
      usleep(static_cast<useconds_t>(interval) * 1000);
      const double f = static_cast<double>(i) / steps;
      live_drag_post(window, NSEventTypeLeftMouseDragged,
                     NSMakePoint(corner.x + dw * f, corner.y - dh * f),
                     ++number);
    }
    // The final position once more, then up, each a tick apart: the loop
    // sizes from the last drag it processed, and a mouse-up moves nothing.
    usleep(static_cast<useconds_t>(interval) * 1000);
    live_drag_post(window, NSEventTypeLeftMouseDragged,
                   NSMakePoint(corner.x + dw, corner.y - dh), ++number);
    usleep(static_cast<useconds_t>(interval) * 1000);
    live_drag_post(window, NSEventTypeLeftMouseUp,
                   NSMakePoint(corner.x + dw, corner.y - dh), ++number);
    LiveDrag &x = live_drag();
    std::lock_guard<std::mutex> g(x.mu);
    x.posting = false;
  });
  return 1;
}

extern "C" int metal_live_resize_drag_poll(int *started, int *posting,
                                           int *steps, int *draws_at_start,
                                           int *draws_at_end, int *start_w,
                                           int *start_h, int *end_w,
                                           int *end_h) {
  using namespace afterhours::graphics::window_macos_detail;
  LiveDrag &d = live_drag();
  std::lock_guard<std::mutex> g(d.mu);
  *started = d.started ? 1 : 0;
  *posting = d.posting ? 1 : 0;
  *steps = static_cast<int>(d.steps.size());
  *draws_at_start = d.draws_at_start;
  *draws_at_end = d.ended ? d.draws_at_end : live_resize_draw_count();
  *start_w = d.start_w;
  *start_h = d.start_h;
  *end_w = d.end_w;
  *end_h = d.end_h;
  return d.ended ? 1 : 0;
}

extern "C" int metal_live_resize_drag_step(int index, int *w, int *h,
                                           int *draws) {
  using namespace afterhours::graphics::window_macos_detail;
  LiveDrag &d = live_drag();
  std::lock_guard<std::mutex> g(d.mu);
  if (index < 0 || index >= static_cast<int>(d.steps.size()))
    return 0;
  *w = d.steps[index].w;
  *h = d.steps[index].h;
  *draws = d.steps[index].draws;
  return 1;
}

#endif
