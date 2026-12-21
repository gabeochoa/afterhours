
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


 // ── A file drop destination AppKit can resolve ──
//
// Sokol registers its window for file URLs and implements the drop there,
// but AppKit resolves a drag against the view under the cursor, and the
// content view is registered for nothing. A real cross-process drag ended
// with operation=0 over a window that believed it took files, which is
// exactly the kind of thing only a native driver can see: every synthetic
// drop in this repo wrote the pending list directly.
//
// So the view is registered too, and forwards to the window's own
// implementation. Only where the view class has no method of its own, so an
// app category that wants the drop itself keeps it.
namespace afterhours::graphics::window_macos_detail {

inline bool own_method(Class cls, SEL selector) {
  unsigned int count = 0;
  Method *methods = class_copyMethodList(cls, &count);
  bool found = false;
  for (unsigned int i = 0; i < count; ++i)
    found = found || method_getName(methods[i]) == selector;
  free(methods);
  return found;
}

inline NSDragOperation forward_drag_operation(id view, SEL selector,
                                              id<NSDraggingInfo> sender) {
  NSWindow *window = [(NSView *)view window];
  if (![window respondsToSelector:selector])
    return NSDragOperationNone;
  using Fn = NSDragOperation (*)(id, SEL, id<NSDraggingInfo>);
  return reinterpret_cast<Fn>([window methodForSelector:selector])(window,
                                                                    selector,
                                                                    sender);
}
inline BOOL forward_drag_bool(id view, SEL selector,
                              id<NSDraggingInfo> sender) {
  NSWindow *window = [(NSView *)view window];
  if (![window respondsToSelector:selector])
    return YES;
  using Fn = BOOL (*)(id, SEL, id<NSDraggingInfo>);
  return reinterpret_cast<Fn>([window methodForSelector:selector])(window,
                                                                    selector,
                                                                    sender);
}

} // namespace afterhours::graphics::window_macos_detail

extern "C" void metal_install_file_drop_destination(void) {
  using namespace afterhours::graphics::window_macos_detail;
  if (!_sapp.valid)
    return;
  NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
  NSView *content = [window contentView];
  if (!content)
    return;
  Class view = [content class];
  const struct {
    SEL selector;
    IMP implementation;
  } forwards[] = {
      {@selector(draggingEntered:),
       reinterpret_cast<IMP>(forward_drag_operation)},
      {@selector(draggingUpdated:),
       reinterpret_cast<IMP>(forward_drag_operation)},
      {@selector(prepareForDragOperation:),
       reinterpret_cast<IMP>(forward_drag_bool)},
      {@selector(performDragOperation:),
       reinterpret_cast<IMP>(forward_drag_bool)},
  };
  for (const auto &forward : forwards) {
    if (own_method(view, forward.selector))
      continue;
    Method window_method =
        class_getInstanceMethod([window class], forward.selector);
    class_addMethod(view, forward.selector, forward.implementation,
                    window_method ? method_getTypeEncoding(window_method)
                                  : "Q@:@");
  }
  [content registerForDraggedTypes:@[ NSPasteboardTypeFileURL ]];
}

#if defined(AFTER_HOURS_ENABLE_E2E_TESTING)
// ── The native input driver ──
//
// Injected input never meets AppKit. A script could drag a tab all day while
// a person could not, for three separate reasons: the harness lends a script
// full cadence, a posted mouse-down does not move the window server's cursor
// and AppKit's drag manager follows that cursor, and a synthetic drop cannot
// see AppKit resolve a destination, a source that writes its files lazily, an
// inactive window, or a frame loop that has gone quiet.
//
// So this posts CGEvents at the HID tap -- the pointer itself -- and drags
// files in from another process's window so AppKit builds the dragging info
// and resolves the destination itself. It needs the Accessibility grant
// (CGPreflightPostEventAccess, asked before anything moves) and a
// machine-wide cursor lock, which the harness half holds: there is one
// cursor on a machine, and a gate that cannot run beside anything else should
// say so rather than fight another gate for it.
//
// Test-only, and only in a translation unit built with
// AFTER_HOURS_ENABLE_E2E_TESTING, which the implementation unit has to be
// built with too. A shipped binary carries none of it.
//
// Points arrive in the window content's logical space, top-left. The
// letterbox is the harness half's to apply, because this file cannot see a
// resolution.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <mach-o/dyld.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace afterhours::graphics::window_macos_detail {

inline NSWindow *native_window() {
  if (!_sapp.valid)
    return nil;
  return (__bridge NSWindow *)sapp_macos_get_window();
}

inline NSPoint content_to_screen(NSWindow *window, float x, float y) {
  const NSRect content = [[window contentView] frame];
  const NSPoint base = NSMakePoint(content.origin.x + x,
                                   content.origin.y + content.size.height - y);
  return NSMakePoint(window.frame.origin.x + base.x,
                     window.frame.origin.y + base.y);
}

inline CGPoint screen_to_cg(NSPoint screen) {
  // AppKit measures up from the primary screen's bottom-left; CoreGraphics
  // measures down from its top-left. The primary screen is screens[0], not
  // whichever one happens to hold the key window.
  const CGFloat height = [NSScreen screens].firstObject.frame.size.height;
  return CGPointMake(screen.x, height - screen.y);
}

inline bool &cursor_saved() {
  static bool s = false;
  return s;
}
inline NSPoint &saved_cursor() {
  static NSPoint s = {0, 0};
  return s;
}

// 0 move, 1 down, 2 dragged, 3 up. The first post remembers where the
// person's cursor was, because a gate that leaves it in a corner of a test
// window is a gate people stop running.
inline void cg_post(int phase, NSPoint screen) {
  if (!cursor_saved()) {
    cursor_saved() = true;
    saved_cursor() = [NSEvent mouseLocation];
  }
  const CGEventType types[4] = {kCGEventMouseMoved, kCGEventLeftMouseDown,
                                kCGEventLeftMouseDragged,
                                kCGEventLeftMouseUp};
  CGEventRef event = CGEventCreateMouseEvent(nullptr, types[phase & 3],
                                             screen_to_cg(screen),
                                             kCGMouseButtonLeft);
  if (!event)
    return;
  CGEventSetIntegerValueField(event, kCGMouseEventClickState, 1);
  CGEventPost(kCGHIDEventTap, event);
  CFRelease(event);
}

inline pid_t &source_pid() {
  static pid_t s = 0;
  return s;
}
inline std::string &source_ready() {
  static std::string s;
  return s;
}
inline std::string &source_result() {
  static std::string s;
  return s;
}

} // namespace afterhours::graphics::window_macos_detail

extern "C" int metal_native_has_window(void) {
  return afterhours::graphics::window_macos_detail::native_window() != nil;
}

extern "C" void metal_native_window_size(int *width, int *height) {
  NSWindow *window = afterhours::graphics::window_macos_detail::native_window();
  const NSSize size = window ? [[window contentView] frame].size : NSZeroSize;
  *width = (int)size.width;
  *height = (int)size.height;
}

// Frontmost, because that is the state a person's input arrives in: menu key
// equivalents are dispatched to the main menu, and a background app's menu
// never answers. The level is left alone: a window raised toward floating is
// not the window a person drags onto, and the cursor lock is what keeps
// another gate away.
extern "C" void metal_native_activate(void) {
  NSWindow *window = afterhours::graphics::window_macos_detail::native_window();
  if (!window)
    return;
  [NSApp activateIgnoringOtherApps:YES];
  [window makeKeyAndOrderFront:nil];
}

extern "C" int metal_native_can_post(void) {
  return CGPreflightPostEventAccess() ? 1 : 0;
}

extern "C" void metal_native_cg_mouse(int phase, float x, float y) {
  using namespace afterhours::graphics::window_macos_detail;
  NSWindow *window = native_window();
  if (!window)
    return;
  cg_post(phase, content_to_screen(window, x, y));
}

extern "C" void metal_native_restore_cursor(void) {
  using namespace afterhours::graphics::window_macos_detail;
  if (!cursor_saved())
    return;
  cg_post(0, saved_cursor());
  cursor_saved() = false;
}

extern "C" int metal_native_file_source_start(const char *paths, float x,
                                              float y) {
  using namespace afterhours::graphics::window_macos_detail;
  NSWindow *window = native_window();
  if (!window || !paths || !*paths)
    return 0;
  char self[4096] = {};
  uint32_t size = sizeof(self);
  if (_NSGetExecutablePath(self, &size) != 0)
    return 0;
  const std::string stem = "/tmp/afterhours-drag-source-" +
                           std::to_string(getpid()) + "-" +
                           std::to_string((long long)time(nullptr));
  source_ready() = stem + ".ready";
  source_result() = stem + ".result";
  const NSPoint centre = content_to_screen(window, x, y);
  std::vector<std::string> args = {self,
                                   "--afterhours-drag-source",
                                   source_ready(),
                                   source_result(),
                                   std::to_string(centre.x),
                                   std::to_string(centre.y)};
  for (const char *at = paths; *at;) {
    const char *end = std::strchr(at, '\n');
    args.emplace_back(at, end ? end : at + std::strlen(at));
    if (!end)
      break;
    at = end + 1;
  }
  std::vector<char *> argv;
  for (std::string &a : args)
    argv.push_back(a.data());
  argv.push_back(nullptr);
  source_pid() = 0;
  return posix_spawn(&source_pid(), self, nullptr, nullptr, argv.data(),
                     environ) == 0;
}

extern "C" int metal_native_file_source_ready(void) {
  using namespace afterhours::graphics::window_macos_detail;
  return !source_ready().empty() && access(source_ready().c_str(), F_OK) == 0;
}

extern "C" int metal_native_file_source_finished(char *out, int cap) {
  using namespace afterhours::graphics::window_macos_detail;
  std::FILE *f =
      source_result().empty() ? nullptr : std::fopen(source_result().c_str(), "r");
  if (!f)
    return 0;
  const std::size_t n =
      out && cap > 1 ? std::fread(out, 1, (std::size_t)cap - 1, f) : 0;
  std::fclose(f);
  if (out && cap > 0)
    out[n] = '\0';
  if (source_pid() > 0) {
    int status = 0;
    if (waitpid(source_pid(), &status, WNOHANG) == source_pid())
      source_pid() = 0;
  }
  return 1;
}

extern "C" void metal_native_file_source_stop(void) {
  using namespace afterhours::graphics::window_macos_detail;
  if (source_pid() > 0) {
    kill(source_pid(), SIGTERM);
    int status = 0;
    waitpid(source_pid(), &status, 0);
    source_pid() = 0;
  }
  if (!source_ready().empty())
    unlink(source_ready().c_str());
  if (!source_result().empty())
    unlink(source_result().c_str());
  source_ready().clear();
  source_result().clear();
}

// The other process. Deliberately plain: one small window, one view that
// begins a dragging session with the files it was handed when a real press
// lands on it, and one line of result when AppKit says the session ended. It
// never touches a setting, a store or a backend, and it leaves on its own if
// nobody drags it, so a failed gate does not strand a window on the machine.
@interface AfterhoursDragSourceView : NSView <NSDraggingSource>
@property(nonatomic, strong) NSArray<NSURL *> *files;
@property(nonatomic, strong) NSString *resultPath;
@end

@implementation AfterhoursDragSourceView
- (BOOL)acceptsFirstMouse:(NSEvent *)event {
  (void)event;
  return YES;
}
- (void)drawRect:(NSRect)rect {
  [[NSColor windowBackgroundColor] setFill];
  NSRectFill(rect);
  [@"files" drawAtPoint:NSMakePoint(12, 30)
         withAttributes:@{
           NSForegroundColorAttributeName : [NSColor labelColor]
         }];
}
- (NSDragOperation)draggingSession:(NSDraggingSession *)session
    sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
  (void)session;
  (void)context;
  return NSDragOperationCopy;
}
- (void)draggingSession:(NSDraggingSession *)session
           endedAtPoint:(NSPoint)point
              operation:(NSDragOperation)operation {
  (void)session;
  NSString *line = [NSString
      stringWithFormat:@"operation=%lu ended=%.0f,%.0f files=%lu\n",
                       (unsigned long)operation, point.x, point.y,
                       (unsigned long)self.files.count];
  [line writeToFile:self.resultPath
         atomically:YES
           encoding:NSUTF8StringEncoding
              error:nil];
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC),
                 dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; });
}
- (void)mouseDown:(NSEvent *)event {
  NSMutableArray<NSDraggingItem *> *items = [NSMutableArray array];
  for (NSURL *url in self.files) {
    NSDraggingItem *item =
        [[NSDraggingItem alloc] initWithPasteboardWriter:url];
    [item setDraggingFrame:NSMakeRect(0, 0, 64, 20) contents:nil];
    [items addObject:item];
  }
  [self beginDraggingSessionWithItems:items event:event source:self];
}
@end

extern "C" int metal_native_drag_source_main(int argc, char *argv[]) {
  // --afterhours-drag-source <ready> <result> <screen x> <screen y> <path...>
  if (argc < 7)
    return 2;
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    const CGFloat cx = atof(argv[4]), cy = atof(argv[5]);
    NSWindow *window = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(cx - 70, cy - 40, 140, 80)
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];
    window.level = NSFloatingWindowLevel;
    window.hasShadow = YES;
    AfterhoursDragSourceView *view =
        [[AfterhoursDragSourceView alloc] initWithFrame:NSMakeRect(0, 0, 140, 80)];
    NSMutableArray<NSURL *> *files = [NSMutableArray array];
    for (int i = 6; i < argc; ++i)
      [files addObject:[NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[i]]]];
    view.files = files;
    view.resultPath = [NSString stringWithUTF8String:argv[3]];
    window.contentView = view;
    [window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    NSString *ready = [NSString stringWithUTF8String:argv[2]];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC),
                   dispatch_get_main_queue(), ^{
                     [@"ready\n" writeToFile:ready
                                  atomically:YES
                                    encoding:NSUTF8StringEncoding
                                       error:nil];
                   });
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 30 * NSEC_PER_SEC),
                   dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; });
    [NSApp run];
  }
  return 0;
}
#endif

#endif
