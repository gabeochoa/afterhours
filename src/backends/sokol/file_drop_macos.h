#pragma once

// The macOS drop destination: NSDraggingDestination on sokol's content view,
// feeding afterhours::file_drop::events().
//
// Included by capture_impl.h, so it lives in the one SOKOL_IMPL
// Objective-C++ TU a consumer already has and header-only behaviour is
// unchanged.
//
// Why not sokol's own dragndrop: it registers the WINDOW and hands back bare
// paths, capped, with no draggingEntered of ours to run -- so there is no
// point to route a drop to the pane under it, no hover to highlight with, no
// declared types, and no image data for a picture dragged out of a browser.
// Why not a category on MTKView: an app that wrote its own destination while
// waiting for this one has exactly that category, and two categories
// implementing the same methods is a coin flip at load time whether or not
// the feature is turned on. The methods are added to sokol's view subclass
// when a destination is installed, and not before. Replacing the window's
// delegate would take sokol's resize and close callbacks away from it, and
// an overlay view has to be hit-testable to be found, which means eating
// every mouse event the UI needs.

#if defined(__APPLE__) && defined(AFTER_HOURS_USE_METAL)

#import <AppKit/AppKit.h>
#import <MetalKit/MetalKit.h>
#import <objc/runtime.h>

#include "../../file_drop.h"
#include "../../frame_loop.h"

#include <algorithm>
#include <set>
#include <string>
#include <vector>

namespace afterhours::graphics::file_drop_macos_detail {

// One window, one view, one drag at a time -- AppKit's own model. `active`
// is what tells draggingEnded a cancellation from the ordinary end of a
// drag that already performed or already left.
inline bool &drag_active() {
  static bool active = false;
  return active;
}
inline bool &draw_scheduled() {
  static bool scheduled = false;
  return scheduled;
}

// A drag does not wait on the display link. An inactive or partly covered
// window can have its frames paused, and an on-demand loop has no reason to
// run one at all, so a file let go over either sat in the queue until
// something else happened to draw. Request the frame and draw it on the next
// run-loop turn, coalesced: a drag crossing the window is not a frame a
// pointer sample.
inline void wake(NSView *view) {
  frame_loop::request_frame();
  if (draw_scheduled() || !sapp_isvalid())
    return;
  draw_scheduled() = true;
  dispatch_async(dispatch_get_main_queue(), ^{
    draw_scheduled() = false;
    if (sapp_isvalid())
      [view draw];
  });
}

inline NSArray<NSString *> *image_types() {
  return @[
    @"public.png", @"public.jpeg", @"org.webmproject.webp",
    @"com.compuserve.gif", NSPasteboardTypeTIFF
  ];
}
inline NSArray<NSString *> *registered_types() {
  NSMutableArray<NSString *> *types = [NSMutableArray
      arrayWithObjects:NSPasteboardTypeFileURL, @"NSFilenamesPboardType", nil];
  [types addObjectsFromArray:image_types()];
  return types;
}

inline bool board_carries_a_drag(NSPasteboard *board) {
  for (NSString *type in registered_types())
    if ([[board types] containsObject:type])
      return true;
  return false;
}

// Content points, top-left origin: the space the UI lays out in.
// draggingLocation is window base, bottom-left, and converting through the
// view keeps that honest if the shell ever insets the content.
inline void fill_point(NSView *view, id<NSDraggingInfo> sender,
                       file_drop::Event &event) {
  const NSPoint point =
      [view convertPoint:[sender draggingLocation] fromView:nil];
  event.x = static_cast<float>(point.x);
  event.y = static_cast<float>([view isFlipped]
                                   ? point.y
                                   : [view bounds].size.height - point.y);
  event.has_point = true;
}

inline file_drop::Event describe(NSView *view, id<NSDraggingInfo> sender,
                                 file_drop::EventType type) {
  NSPasteboard *board = [sender draggingPasteboard];
  file_drop::Event event;
  event.type = type;
  fill_point(view, sender, event);
  for (NSString *declared in [board types])
    if (const char *utf8 = [declared UTF8String])
      event.types.emplace_back(utf8);
  // Items, not files read out of them: a lazy source has not written the
  // data behind its types yet, and counting must not be the thing that asks.
  // A filenames list is the exception -- one item carrying every name, and
  // the list is already there.
  size_t count = static_cast<size_t>([[board pasteboardItems] count]);
  id names = [board propertyListForType:@"NSFilenamesPboardType"];
  if ([names isKindOfClass:[NSArray class]])
    count = std::max(count, static_cast<size_t>([names count]));
  event.count = std::max<size_t>(count, 1);
  return event;
}

// Sources differ in what they write behind a file-URL type: some carry the
// old filenames list, some only the URL string on each item. Reading one
// spelling and calling the rest empty is how a drop AppKit delivered still
// stages nothing.
inline NSArray<NSURL *> *dragged_files(NSPasteboard *board) {
  NSArray<NSURL *> *urls = [board
      readObjectsForClasses:@[ [NSURL class] ]
                    options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
  if ([urls count] > 0)
    return urls;
  NSMutableArray<NSURL *> *out = [NSMutableArray array];
  id names = [board propertyListForType:@"NSFilenamesPboardType"];
  if ([names isKindOfClass:[NSArray class]])
    for (id name in names)
      if ([name isKindOfClass:[NSString class]] && [name length] > 0)
        [out addObject:[NSURL fileURLWithPath:name]];
  if ([out count] > 0)
    return out;
  for (NSPasteboardItem *item in [board pasteboardItems]) {
    NSString *text = [item stringForType:NSPasteboardTypeFileURL];
    NSURL *url = [text length] > 0 ? [NSURL URLWithString:text] : nil;
    if (url != nil && [url isFileURL])
      [out addObject:url];
  }
  return out;
}

inline std::optional<file_drop::Image> image_from_data(NSString *type,
                                                       NSData *data) {
  if (data == nil || [data length] == 0)
    return std::nullopt;
  // A TIFF-only source gets PNG: handing over bytes no decoder in the tree
  // reads is a drop that arrived and still did nothing.
  if ([type isEqualToString:NSPasteboardTypeTIFF]) {
    NSBitmapImageRep *rep = [NSBitmapImageRep imageRepWithData:data];
    NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG
                                    properties:@{}];
    if (png == nil || [png length] == 0)
      return std::nullopt;
    data = png;
    type = @"public.png";
  }
  file_drop::Image image;
  image.type = [type UTF8String];
  const auto *bytes = static_cast<const uint8_t *>([data bytes]);
  image.bytes.assign(bytes, bytes + [data length]);
  return image;
}

inline std::vector<file_drop::Image> dragged_images(NSPasteboard *board,
                                                     bool files_arrived) {
  std::vector<file_drop::Image> images;
  for (NSPasteboardItem *item in [board pasteboardItems]) {
    // A file's own preview is not a second drop.
    if (files_arrived &&
        [[item types] containsObject:NSPasteboardTypeFileURL])
      continue;
    for (NSString *type in image_types()) {
      if (auto image = image_from_data(type, [item dataForType:type])) {
        images.push_back(std::move(*image));
        break;
      }
    }
  }
  if (!images.empty() || files_arrived)
    return images;
  // Nothing per item: the board as a whole, then whatever NSImage can make
  // of it.
  for (NSString *type in image_types())
    if (auto image = image_from_data(type, [board dataForType:type]))
      return {std::move(*image)};
  NSImage *image = [[NSImage alloc] initWithPasteboard:board];
  if (image != nil)
    if (auto converted =
            image_from_data(NSPasteboardTypeTIFF, [image TIFFRepresentation]))
      return {std::move(*converted)};
  return images;
}

// The types decide, not the data behind them. Reading the files here and
// answering None when that came back empty refuses a promise a lazy source
// has not filled in yet -- and None at entered is final, because AppKit does
// not ask a destination twice. Registration already narrowed what can
// arrive; perform is where the data has to be real.
inline NSDragOperation entered_or_moved(NSView *view,
                                        id<NSDraggingInfo> sender,
                                        file_drop::EventType type) {
  if (!file_drop::enabled() ||
      !board_carries_a_drag([sender draggingPasteboard]))
    return NSDragOperationNone;
  drag_active() = true;
  file_drop::push_event(describe(view, sender, type));
  wake(view);
  return NSDragOperationCopy;
}

inline NSDragOperation dragging_entered(id self, SEL, id<NSDraggingInfo> sender) {
  return entered_or_moved(self, sender, file_drop::EventType::Entered);
}
inline NSDragOperation dragging_updated(id self, SEL, id<NSDraggingInfo> sender) {
  return entered_or_moved(self, sender,
                          drag_active() ? file_drop::EventType::Moved
                                        : file_drop::EventType::Entered);
}
inline BOOL wants_periodic_updates(id, SEL) { return YES; }
inline void dragging_exited(id self, SEL, id<NSDraggingInfo> sender) {
  if (!drag_active())
    return;
  drag_active() = false;
  file_drop::push_event(describe(self, sender, file_drop::EventType::Exited));
  wake(self);
}
inline void dragging_ended(id self, SEL, id<NSDraggingInfo> sender) {
  if (!drag_active())
    return;
  drag_active() = false;
  file_drop::push_event(
      describe(self, sender, file_drop::EventType::Cancelled));
  wake(self);
}
inline BOOL prepare_for_drag(id, SEL, id<NSDraggingInfo> sender) {
  return file_drop::enabled() &&
         board_carries_a_drag([sender draggingPasteboard]);
}
inline BOOL perform_drag(id self, SEL, id<NSDraggingInfo> sender) {
  NSPasteboard *board = [sender draggingPasteboard];
  file_drop::Event event =
      describe(self, sender, file_drop::EventType::Performed);
  for (NSURL *url in dragged_files(board))
    if (const char *path = [[url path] fileSystemRepresentation])
      event.paths.emplace_back(path);
  event.images = dragged_images(board, !event.paths.empty());
  event.count = std::max(event.count, event.paths.size() + event.images.size());
  const bool taken = !event.paths.empty() || !event.images.empty();
  drag_active() = false;
  // Sent either way. A drop whose data never became readable is exactly the
  // one an app owes a sentence about, and swallowing it here is how it
  // became "drops do nothing sometimes".
  file_drop::push_event(std::move(event));
  wake(self);
  return taken;
}

inline bool add_destination_methods(Class cls) {
  static std::set<Class> installed;
  if (installed.contains(cls))
    return true;
  struct Method {
    SEL selector;
    IMP implementation;
  };
  const Method methods[] = {
      {@selector(draggingEntered:),
       reinterpret_cast<IMP>(&dragging_entered)},
      {@selector(draggingUpdated:),
       reinterpret_cast<IMP>(&dragging_updated)},
      {@selector(draggingExited:), reinterpret_cast<IMP>(&dragging_exited)},
      {@selector(draggingEnded:), reinterpret_cast<IMP>(&dragging_ended)},
      {@selector(prepareForDragOperation:),
       reinterpret_cast<IMP>(&prepare_for_drag)},
      {@selector(performDragOperation:),
       reinterpret_cast<IMP>(&perform_drag)},
      {@selector(wantsPeriodicDraggingUpdates),
       reinterpret_cast<IMP>(&wants_periodic_updates)},
  };
  for (const Method &method : methods) {
    const objc_method_description described = protocol_getMethodDescription(
        @protocol(NSDraggingDestination), method.selector, NO, YES);
    if (described.types == nullptr ||
        !class_addMethod(cls, method.selector, method.implementation,
                         described.types)) {
      NSLog(@"afterhours: %s already answers %s, so no drop destination "
            @"was installed on it",
            class_getName(cls), sel_getName(method.selector));
      return false;
    }
  }
  class_addProtocol(cls, @protocol(NSDraggingDestination));
  installed.insert(cls);
  return true;
}

} // namespace afterhours::graphics::file_drop_macos_detail

// Install on sokol's window, or on one a test built the same way. False when
// there is no window yet or the view class already has a destination of its
// own, which is a thing to say rather than a drop that quietly goes nowhere.
extern "C" bool metal_install_file_drop_destination(const void *window_ptr) {
  using namespace afterhours::graphics::file_drop_macos_detail;
  NSWindow *window = window_ptr != nullptr
                         ? (__bridge NSWindow *)window_ptr
                         : (__bridge NSWindow *)sapp_macos_get_window();
  NSView *view = [window contentView];
  if (window == nil || view == nil)
    return false;
  if (!add_destination_methods([view class]))
    return false;
  // One destination. Sokol registered the window in its init and would
  // collect a drop that missed the content view into a buffer nobody
  // enabled, which is a drop that looked accepted and went nowhere.
  [window unregisterDraggedTypes];
  [view registerForDraggedTypes:registered_types()];
  afterhours::file_drop::set_support(
      afterhours::file_drop::Support::Destination);
  return true;
}

#endif
