#pragma once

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

inline bool drag_active = false; // tells draggingEnded a cancel from a perform/exit
inline bool draw_scheduled = false;

// On-demand/paused windows need an explicit frame, coalesced per run-loop turn.
inline void wake(NSView *view) {
  frame_loop::request_frame();
  if (draw_scheduled || !sapp_isvalid())
    return;
  draw_scheduled = true;
  dispatch_async(dispatch_get_main_queue(), ^{
    draw_scheduled = false;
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
  size_t count = static_cast<size_t>([[board pasteboardItems] count]);
  id names = [board propertyListForType:@"NSFilenamesPboardType"];
  if ([names isKindOfClass:[NSArray class]])
    count = std::max(count, static_cast<size_t>([names count]));
  event.count = std::max<size_t>(count, 1);
  return event;
}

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

// Types decide here; None at entered is final, so lazy data is read only at perform.
inline NSDragOperation entered_or_moved(NSView *view,
                                        id<NSDraggingInfo> sender,
                                        file_drop::EventType type) {
  if (!file_drop::enabled() ||
      !board_carries_a_drag([sender draggingPasteboard]))
    return NSDragOperationNone;
  drag_active = true;
  file_drop::push_event(describe(view, sender, type));
  wake(view);
  return NSDragOperationCopy;
}

inline NSDragOperation dragging_entered(id self, SEL, id<NSDraggingInfo> sender) {
  return entered_or_moved(self, sender, file_drop::EventType::Entered);
}
inline NSDragOperation dragging_updated(id self, SEL, id<NSDraggingInfo> sender) {
  return entered_or_moved(self, sender,
                          drag_active ? file_drop::EventType::Moved
                                        : file_drop::EventType::Entered);
}
inline BOOL wants_periodic_updates(id, SEL) { return YES; }
inline void finish_drag(id self, id<NSDraggingInfo> sender,
                        file_drop::EventType type) {
  if (!drag_active)
    return;
  drag_active = false;
  file_drop::push_event(describe(self, sender, type));
  wake(self);
}
inline void dragging_exited(id self, SEL, id<NSDraggingInfo> sender) {
  finish_drag(self, sender, file_drop::EventType::Exited);
}
inline void dragging_ended(id self, SEL, id<NSDraggingInfo> sender) {
  finish_drag(self, sender, file_drop::EventType::Cancelled);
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
  drag_active = false;
  file_drop::push_event(std::move(event)); // even empty: app owes a sentence
  wake(self);
  return taken;
}

// Subclass methods at install, never an MTKView category an app may also have.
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
  [window unregisterDraggedTypes];
  [view registerForDraggedTypes:registered_types()];
  afterhours::file_drop::set_support(
      afterhours::file_drop::Support::Destination);
  return true;
}

#endif
