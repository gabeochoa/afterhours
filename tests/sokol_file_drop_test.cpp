#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/file_drop.h>
#include <afterhours/src/frame_loop.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#import <AppKit/AppKit.h>
#import <MetalKit/MetalKit.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <unistd.h>

extern "C" bool metal_install_file_drop_destination(const void *window);

namespace fd = afterhours::file_drop;

static int checks = 0, failures = 0;
static void check(bool cond, const char *what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what);
  }
}

@interface AfterhoursTestDrag : NSObject <NSDraggingInfo>
@property(nonatomic, strong) NSPasteboard *board;
@property(nonatomic, assign) NSWindow *window;
@property(nonatomic, assign) NSPoint location;
@property(nonatomic, assign) NSDragOperation lastOperation;
@end

@implementation AfterhoursTestDrag
- (NSWindow *)draggingDestinationWindow { return self.window; }
- (NSDragOperation)draggingSourceOperationMask { return NSDragOperationCopy; }
- (NSPoint)draggingLocation { return self.location; }
- (NSPoint)draggedImageLocation { return self.location; }
- (NSImage *)draggedImage { return nil; }
- (NSPasteboard *)draggingPasteboard { return self.board; }
- (id)draggingSource { return nil; }
- (NSInteger)draggingSequenceNumber { return 1; }
- (void)slideDraggedImageTo:(NSPoint)point { (void)point; }
- (NSArray<NSString *> *)namesOfPromisedFilesDroppedAtDestination:(NSURL *)url {
  (void)url;
  return @[];
}
- (NSDraggingFormation)draggingFormation { return NSDraggingFormationDefault; }
- (void)setDraggingFormation:(NSDraggingFormation)formation { (void)formation; }
- (BOOL)animatesToDestination { return NO; }
- (void)setAnimatesToDestination:(BOOL)flag { (void)flag; }
- (NSInteger)numberOfValidItemsForDrop { return 1; }
- (void)setNumberOfValidItemsForDrop:(NSInteger)count { (void)count; }
- (void)enumerateDraggingItemsWithOptions:(NSDraggingItemEnumerationOptions)options
                                  forView:(NSView *)view
                                  classes:(NSArray<Class> *)classes
                            searchOptions:(NSDictionary<NSPasteboardReadingOptionKey, id> *)search
                               usingBlock:(void (^)(NSDraggingItem *, NSInteger, BOOL *))block {
  (void)options; (void)view; (void)classes; (void)search; (void)block;
}
- (NSRect)draggingImageBounds { return NSZeroRect; }
- (NSSpringLoadingHighlight)springLoadingHighlight { return NSSpringLoadingHighlightNone; }
- (void)resetSpringLoading {}
- (NSDragOperation)_lastDragDestinationOperation { return self.lastOperation; }
@end

// Offscreen and small enough AppKit will not constrain it to a CI display.
static NSWindow *make_sokol_window() {
  Class window_class = NSClassFromString(@"_sapp_macos_window");
  Class view_class = NSClassFromString(@"_sapp_macos_view");
  if (window_class == Nil || view_class == Nil)
    return nil;
  NSWindow *window = [[window_class alloc]
      initWithContentRect:NSMakeRect(-4000, -4000, 800, 500)
                styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                           NSWindowStyleMaskResizable)
                  backing:NSBackingStoreBuffered
                    defer:NO];
  MTKView *view = [[view_class alloc] init];
  [view updateTrackingAreas];
  view.device = MTLCreateSystemDefaultDevice();
  window.contentView = view;
  [window orderFrontRegardless];
  return window;
}

static NSPasteboard *fresh_board() {
  static int n = 0;
  NSPasteboard *board = [NSPasteboard
      pasteboardWithName:[NSString stringWithFormat:@"afterhours-drop-%d-%d",
                                                     getpid(), n++]];
  [board clearContents];
  return board;
}
static NSPasteboard *board_with_files(const std::vector<std::string> &paths) {
  NSPasteboard *board = fresh_board();
  NSMutableArray *urls = [NSMutableArray array];
  for (const std::string &path : paths)
    [urls addObject:[NSURL
        fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]]];
  [board writeObjects:urls];
  return board;
}
static NSData *picture(NSBitmapImageFileType type) {
  NSBitmapImageRep *rep =
      [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
                                               pixelsWide:4
                                               pixelsHigh:3
                                            bitsPerSample:8
                                          samplesPerPixel:4
                                                 hasAlpha:YES
                                                 isPlanar:NO
                                           colorSpaceName:NSDeviceRGBColorSpace
                                              bytesPerRow:0
                                             bitsPerPixel:0];
  return [rep representationUsingType:type properties:@{}];
}

static NSView *destination_for(NSWindow *window, NSPasteboard *board,
                               NSPoint location) {
  NSView *hit = [[window contentView] hitTest:location];
  for (NSView *view = hit; view != nil; view = [view superview])
    for (NSString *type in [view registeredDraggedTypes])
      if ([[board types] containsObject:type])
        return view;
  return nil;
}

struct Drag {
  NSView *destination = nil;
  AfterhoursTestDrag *info = nil;
};
static Drag begin_drag(NSWindow *window, NSPasteboard *board,
                       NSPoint location = NSMakePoint(700, 110)) {
  Drag drag;
  drag.info = [[AfterhoursTestDrag alloc] init];
  drag.info.board = board;
  drag.info.window = window;
  drag.info.location = location;
  drag.destination = destination_for(window, board, location);
  return drag;
}
static bool deliver(const Drag &drag) {
  if (drag.destination == nil)
    return false;
  const NSDragOperation entered = [drag.destination draggingEntered:drag.info];
  drag.info.lastOperation = entered;
  if (entered == NSDragOperationNone)
    return false;
  if ([drag.destination draggingUpdated:drag.info] == NSDragOperationNone) {
    [drag.destination draggingExited:drag.info];
    return false;
  }
  if (![drag.destination prepareForDragOperation:drag.info])
    return false;
  const bool performed = [drag.destination performDragOperation:drag.info];
  [drag.destination draggingEnded:drag.info];
  return performed;
}

static const fd::Event *performed(const std::vector<fd::Event> &events) {
  for (const auto &e : events)
    if (e.type == fd::EventType::Performed)
      return &e;
  return nullptr;
}

// --windowed <dir> only: real cross-process drag app, never the default.
namespace {
namespace g = afterhours::graphics;
using afterhours::Color;

void capture_drawable(const std::filesystem::path &path) {
  NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
  MTKView *view = (MTKView *)[window contentView];
  id<MTLTexture> src = [[view currentDrawable] texture];
  if (src == nil)
    return;
  MTLTextureDescriptor *desc = [MTLTextureDescriptor
      texture2DDescriptorWithPixelFormat:[src pixelFormat]
                                   width:[src width]
                                  height:[src height]
                               mipmapped:NO];
  desc.usage = MTLTextureUsageShaderRead;
  desc.storageMode = MTLStorageModeShared;
  id<MTLDevice> device = (__bridge id<MTLDevice>)sg_mtl_device();
  id<MTLTexture> shared = [device newTextureWithDescriptor:desc];
  id<MTLCommandQueue> queue =
      (__bridge id<MTLCommandQueue>)sg_mtl_command_queue();
  id<MTLCommandBuffer> cmd = [queue commandBuffer];
  id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
  [blit copyFromTexture:src
            sourceSlice:0
            sourceLevel:0
           sourceOrigin:MTLOriginMake(0, 0, 0)
             sourceSize:MTLSizeMake([src width], [src height], 1)
              toTexture:shared
       destinationSlice:0
       destinationLevel:0
      destinationOrigin:MTLOriginMake(0, 0, 0)];
  [blit endEncoding];
  [cmd commit];
  [cmd waitUntilCompleted];
  const int w = static_cast<int>([src width]), h = static_cast<int>([src height]);
  std::vector<uint8_t> bgra(static_cast<size_t>(w) * h * 4);
  [shared getBytes:bgra.data()
       bytesPerRow:static_cast<NSUInteger>(w) * 4
        fromRegion:MTLRegionMake2D(0, 0, [src width], [src height])
       mipmapLevel:0];
  std::ofstream out(path, std::ios::binary);
  out << "P6\n" << w << ' ' << h << "\n255\n";
  for (size_t i = 0; i + 3 < bgra.size(); i += 4) {
    const char rgb[3] = {static_cast<char>(bgra[i + 2]),
                         static_cast<char>(bgra[i + 1]),
                         static_cast<char>(bgra[i])};
    out.write(rgb, 3);
  }
}

const char *name_of(fd::EventType type) {
  switch (type) {
  case fd::EventType::Entered: return "entered";
  case fd::EventType::Moved: return "moved";
  case fd::EventType::Exited: return "exited";
  case fd::EventType::Performed: return "performed";
  case fd::EventType::Cancelled: return "cancelled";
  }
  return "?";
}

int windowed(const std::filesystem::path &dir) {
  std::filesystem::create_directories(dir);
  std::ofstream log(dir / "events.txt");
  int frames = 0, since_performed = -1;
  bool hover_shot = false;
  std::optional<fd::Event> landed;
  g::RunConfig cfg;
  cfg.width = 640;
  cfg.height = 400;
  cfg.title = "afterhours drop probe";
  cfg.enable_file_drop = true;
  cfg.frame_mode = afterhours::frame_loop::Mode::OnDemand;
  cfg.init = [&] {
    NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
    [(MTKView *)[window contentView] setFramebufferOnly:NO];
    [NSApp activateIgnoringOtherApps:YES];
    [window makeKeyAndOrderFront:nil];
    const NSRect frame = [window frame];
    const NSRect content = [window contentRectForFrameRect:frame];
    std::ofstream ready(dir / "ready.txt");
    ready << "support=" << (fd::support() == fd::Support::Destination)
          << "\nframe=" << frame.origin.x << ',' << frame.origin.y << ','
          << frame.size.width << ',' << frame.size.height
          << "\ncontent=" << content.origin.x << ',' << content.origin.y
          << ',' << content.size.width << ',' << content.size.height
          << "\nscreen_h=" << [[NSScreen mainScreen] frame].size.height
          << "\ndpi=" << sapp_dpi_scale() << "\n";
  };
  cfg.frame = [&] {
    frames++;
    for (const auto &e : fd::events()) {
      log << name_of(e.type) << " x=" << e.x << " y=" << e.y
          << " count=" << e.count << " types=";
      for (size_t i = 0; i < e.types.size(); i++)
        log << (i ? "," : "") << e.types[i];
      for (const auto &path : e.paths)
        log << " path=" << path;
      for (const auto &image : e.images)
        log << " image=" << image.type << ':' << image.bytes.size();
      log << "\n" << std::flush;
      if (e.type == fd::EventType::Performed) {
        landed = e;
        since_performed = 0;
      }
    }
    const auto hover = fd::hover();
    const float w = static_cast<float>(g::get_screen_width());
    const float h = static_cast<float>(g::get_screen_height());
    g::begin_drawing();
    afterhours::draw_rectangle(RectangleType{0, 0, w, h}, Color{24, 24, 28, 255});
    for (int pane = 0; pane < 2; pane++) {
      const float x = pane == 0 ? 24.f : w / 2.f + 12.f;
      const RectangleType rect{x, 60.f, w / 2.f - 36.f, h - 120.f};
      const auto inside = [&](const std::optional<fd::Event> &e) {
        return e && e->x >= rect.x && e->x < rect.x + rect.width &&
               e->y >= rect.y && e->y < rect.y + rect.height;
      };
      const Color fill = inside(landed)  ? Color{34, 92, 58, 255}
                         : inside(hover) ? Color{38, 74, 120, 255}
                                         : Color{44, 46, 54, 255};
      afterhours::draw_rectangle(rect, fill);
      if (inside(hover) || inside(landed)) {
        const Color edge = inside(landed) ? Color{90, 220, 140, 255}
                                          : Color{120, 180, 255, 255};
        afterhours::draw_rectangle(RectangleType{rect.x, rect.y, rect.width, 4}, edge);
        afterhours::draw_rectangle(
            RectangleType{rect.x, rect.y + rect.height - 4, rect.width, 4}, edge);
        afterhours::draw_rectangle(RectangleType{rect.x, rect.y, 4, rect.height}, edge);
        afterhours::draw_rectangle(
            RectangleType{rect.x + rect.width - 4, rect.y, 4, rect.height}, edge);
      }
      if (inside(landed))
        for (size_t i = 0; i < landed->paths.size() + landed->images.size(); i++)
          afterhours::draw_rectangle(
              RectangleType{rect.x + 20.f,
                            rect.y + 20.f + static_cast<float>(i) * 28.f,
                            rect.width - 40.f, 16.f},
              Color{190, 240, 205, 255});
    }
    g::end_drawing();

    if (hover && !hover_shot) {
      hover_shot = true;
      capture_drawable(dir / "hover.ppm");
    }
    if (since_performed >= 0)
      afterhours::frame_loop::request_frame(); // on-demand: finish the gesture
    if (since_performed >= 0 && ++since_performed > 5) {
      capture_drawable(dir / "performed.ppm");
      log << "frames=" << frames << "\n" << std::flush;
      std::printf("windowed: %zu path(s) %zu image(s) at %.0f,%.0f in %d frames\n",
                  landed->paths.size(), landed->images.size(), landed->x,
                  landed->y, frames);
      std::fflush(stdout);
      g::request_quit();
    }
  };
  g::run(cfg);
  return landed ? 0 : 1;
}
} // namespace

int main(int argc, char **argv) {
  if (argc >= 3 && std::string(argv[1]) == "--windowed")
    return windowed(argv[2]);
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    NSWindow *window = make_sokol_window();
    check(window != nil, "sokol's window and view classes are linked");
    if (window == nil)
      return 1;
    check([[(id)window registeredDraggedTypes]
              containsObject:NSPasteboardTypeFileURL],
          "sokol registered its window, as it always does");

    fd::set_enabled(true);
    check(fd::support() == fd::Support::PathsOnly,
          "paths only until a destination exists");
    check(metal_install_file_drop_destination((__bridge const void *)window),
          "the destination installs on sokol's view subclass");
    check(fd::support() == fd::Support::Destination, "and says so");
    check([[(id)window registeredDraggedTypes] count] == 0,
          "one destination: the window is unregistered");
    check([[[window contentView] registeredDraggedTypes]
              containsObject:@"public.png"],
          "pixels are registered for, not only files");

    {
      const NSRect bounds = [[window contentView] bounds];
        const std::vector<std::string> files = {"/tmp/a.png", "/tmp/b.zip",
                                              "/tmp/c.md"};
      Drag drag = begin_drag(window, board_with_files(files));
      check(drag.destination == [window contentView],
            "AppKit's resolution finds the content view");
      check([drag.destination draggingEntered:drag.info] == NSDragOperationCopy,
            "a mixed drop is accepted whole");
      check(fd::hover().has_value() && fd::hover()->count == 3,
            "the hover knows how many and where");
      check(fd::hover()->x == 700.f &&
                fd::hover()->y == static_cast<float>(bounds.size.height) - 110.f,
            "in content space, top-left");
      check(afterhours::frame_loop::frame_requested(),
            "and a frame was asked for, so an idle loop can light it");
      drag.info.location = NSMakePoint(720, 130);
      [drag.destination draggingUpdated:drag.info];
      drag.info.location = NSMakePoint(740, 150);
      [drag.destination draggingUpdated:drag.info];
      check([drag.destination performDragOperation:drag.info], "it performs");
      [drag.destination draggingEnded:drag.info];
      const auto events = fd::events();
      check(events.size() == 3,
            "entered, one coalesced move, performed -- no cancellation after");
      const auto *done = performed(events);
      check(done != nullptr && done->paths == files,
            "every file, in order, the zip included for the app to explain");
      check(done != nullptr && done->x == 740.f &&
                done->y == static_cast<float>(bounds.size.height) - 150.f,
            "at the point it was let go");
      check(done != nullptr && !done->types.empty(),
            "with what the source declared");
      check(!fd::hover().has_value(), "and the highlight is out");
      check(fd::take_dropped_files() == files,
            "the path queue an older app reads still works");
    }

    {
      NSPasteboard *board = fresh_board();
      [board declareTypes:@[ NSPasteboardTypeFileURL ] owner:nil];
      Drag drag = begin_drag(window, board);
      check(drag.destination != nil, "a declared type has a destination");
      check([drag.destination draggingEntered:drag.info] == NSDragOperationCopy,
            "and is not refused for data that is not there yet");
      [board writeObjects:@[ [NSURL fileURLWithPath:@"/tmp/lazy.txt"] ]];
      check([drag.destination performDragOperation:drag.info],
            "perform reads what arrived meanwhile");
      const auto events = fd::events();
      const auto *done = performed(events);
      check(done != nullptr && done->paths.size() == 1 &&
                done->paths[0] == "/tmp/lazy.txt",
            "and the file is the lazy one");
      (void)fd::take_dropped_files();
    }

    {
      NSPasteboard *board = fresh_board();
      [board declareTypes:@[ @"NSFilenamesPboardType" ] owner:nil];
      [board setPropertyList:@[ @"/tmp/one.txt", @"/tmp/two.txt" ]
                     forType:@"NSFilenamesPboardType"];
      check(deliver(begin_drag(window, board)), "a filenames list performs");
      auto events = fd::events();
      const auto *done = performed(events);
      check(done != nullptr && done->paths.size() == 2 &&
                done->count == 2,
            "with both names, counted from the list");
      (void)fd::take_dropped_files();

      NSPasteboard *strings = fresh_board();
      NSPasteboardItem *item = [[NSPasteboardItem alloc] init];
      [item setString:@"file:///tmp/stringy.txt"
              forType:NSPasteboardTypeFileURL];
      [strings writeObjects:@[ item ]];
      check(deliver(begin_drag(window, strings)),
            "a URL string on an item performs");
      events = fd::events();
      done = performed(events);
      check(done != nullptr && done->paths.size() == 1 &&
                done->paths[0] == "/tmp/stringy.txt",
            "and is a path, not a URL");
      (void)fd::take_dropped_files();
    }

    {
      NSPasteboard *board = fresh_board();
      [board declareTypes:@[ NSPasteboardTypePNG ] owner:nil];
      [board setData:picture(NSBitmapImageFileTypePNG)
             forType:NSPasteboardTypePNG];
      check(deliver(begin_drag(window, board)), "a PNG with no file performs");
      auto events = fd::events();
      const auto *done = performed(events);
      check(done != nullptr && done->paths.empty() && done->images.size() == 1,
            "as image bytes, not a temp file");
      check(done != nullptr && done->images[0].type == "public.png" &&
                done->images[0].bytes.size() > 8 &&
                done->images[0].bytes[1] == 'P',
            "in its own format");

      NSPasteboard *tiff = fresh_board();
      [tiff declareTypes:@[ NSPasteboardTypeTIFF ] owner:nil];
      [tiff setData:picture(NSBitmapImageFileTypeTIFF)
            forType:NSPasteboardTypeTIFF];
      check(deliver(begin_drag(window, tiff)), "a TIFF performs");
      events = fd::events();
      done = performed(events);
      check(done != nullptr && done->images.size() == 1 &&
                done->images[0].type == "public.png",
            "converted to something a decoder reads");
    }

    {
      Drag drag = begin_drag(window, board_with_files({"/tmp/a.txt"}));
      [drag.destination draggingEntered:drag.info];
      [drag.destination draggingExited:drag.info];
      [drag.destination draggingEnded:drag.info];
      auto events = fd::events();
      check(events.size() == 2 && events[1].type == fd::EventType::Exited,
            "leaving is exited, and not also cancelled");
      check(!fd::hover().has_value(), "the highlight is out");

      Drag again = begin_drag(window, board_with_files({"/tmp/a.txt"}));
      [again.destination draggingEntered:again.info];
      [again.destination draggingEnded:again.info];
      events = fd::events();
      check(events.size() == 2 && events[1].type == fd::EventType::Cancelled,
            "ending over the window without performing is cancelled");
    }

    {
      NSPasteboard *board = fresh_board();
      [board declareTypes:@[ NSPasteboardTypeFileURL ] owner:nil];
      Drag drag = begin_drag(window, board);
      [drag.destination draggingEntered:drag.info];
      check(![drag.destination performDragOperation:drag.info],
            "AppKit is told nothing was taken");
      const auto events = fd::events();
      const auto *done = performed(events);
      check(done != nullptr && done->paths.empty() && done->images.empty(),
            "and the app still hears about it");
    }

    {
      std::vector<std::string> many;
      for (int i = 0; i < 40; i++)
        many.push_back("/tmp/shot-" + std::to_string(i) + ".png");
      check(deliver(begin_drag(window, board_with_files(many))),
            "forty files perform");
      const auto events = fd::events();
      const auto *done = performed(events);
      check(done != nullptr && done->paths == many, "all forty, not eight");
      (void)fd::take_dropped_files();
    }

    fd::clear();
    std::printf("%d/%d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
  }
}
