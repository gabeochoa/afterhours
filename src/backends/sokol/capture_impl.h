// capture_impl.h
// Metal texture readback and PNG export for the sokol/Metal backend.
//
// Include this file from your sokol_impl.mm AFTER the sokol headers:
//
//   #include <afterhours/src/backends/sokol/capture_impl.h>
//
// Provides extern "C" implementations called by drawing_helpers.h.

#pragma once

#ifdef AFTER_HOURS_USE_METAL

#import <Metal/Metal.h>
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <cstdint>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <vector>

// sokol_gfx must already be included (with SOKOL_IMPL) before this header.

// Resolve an MSAA texture to a non-MSAA texture using a blit command encoder.
// Returns nil if the source is already non-MSAA (caller should read directly).
static id<MTLTexture> metal_resolve_msaa(id<MTLTexture> src) {
  if ([src sampleCount] <= 1)
    return nil;

  MTLTextureDescriptor *desc = [MTLTextureDescriptor
      texture2DDescriptorWithPixelFormat:[src pixelFormat]
                                   width:[src width]
                                  height:[src height]
                               mipmapped:NO];
  desc.usage = MTLTextureUsageShaderRead;
  desc.storageMode = MTLStorageModeShared;

  id<MTLDevice> device = (__bridge id<MTLDevice>)sg_mtl_device();
  id<MTLTexture> resolved = [device newTextureWithDescriptor:desc];
  if (!resolved)
    return nil;

  id<MTLCommandQueue> queue =
      (__bridge id<MTLCommandQueue>)sg_mtl_command_queue();
  id<MTLCommandBuffer> cmd = [queue commandBuffer];
  id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];

  [blit copyFromTexture:src
            sourceSlice:0
            sourceLevel:0
           sourceOrigin:MTLOriginMake(0, 0, 0)
             sourceSize:MTLSizeMake([src width], [src height], 1)
              toTexture:resolved
       destinationSlice:0
       destinationLevel:0
      destinationOrigin:MTLOriginMake(0, 0, 0)];

  [blit endEncoding];
  [cmd commit];
  [cmd waitUntilCompleted];
  return resolved;
}

// Blit-copy a non-MSAA texture into a fresh MTLStorageModeShared texture so the
// CPU can read it with getBytes. Render targets are MTLStorageModePrivate on
// macOS; getBytes on a Private texture returns garbage/zeros. The command buffer
// runs after sokol's already-committed offscreen pass (same queue = ordered),
// and waitUntilCompleted gives us the GPU->done sync point before readback.
// Returns nil on failure.
static id<MTLTexture> metal_copy_to_shared(id<MTLTexture> src) {
  MTLTextureDescriptor *desc = [MTLTextureDescriptor
      texture2DDescriptorWithPixelFormat:[src pixelFormat]
                                   width:[src width]
                                  height:[src height]
                               mipmapped:NO];
  desc.usage = MTLTextureUsageShaderRead;
  desc.storageMode = MTLStorageModeShared;

  id<MTLDevice> device = (__bridge id<MTLDevice>)sg_mtl_device();
  id<MTLTexture> shared = [device newTextureWithDescriptor:desc];
  if (!shared)
    return nil;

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
  return shared;
}

// Read pixels from a sokol sg_image (color attachment / render texture).
// Returns an RGBA8 pixel buffer. Caller must free() the returned pointer.
// Returns nullptr on failure. Handles both MSAA and non-MSAA textures.
static uint8_t *metal_read_image_pixels(sg_image img_id, int width,
                                        int height) {
  // Guard invalid dimensions: width/height <= 0 would malloc(0) + read a
  // zero/negative MTLRegion, and a huge width*height*4 can overflow size_t and
  // under-allocate, so getBytes then writes past the buffer (heap corruption).
  if (width <= 0 || height <= 0)
    return nullptr;
  const size_t px = static_cast<size_t>(width) * static_cast<size_t>(height);
  if (px > SIZE_MAX / 4u) // width*height*4 (RGBA8) would overflow
    return nullptr;

  sg_mtl_image_info info = sg_mtl_query_image_info(img_id);
  id<MTLTexture> tex =
      (__bridge id<MTLTexture>)info.tex[info.active_slot];
  if (!tex)
    return nullptr;
  if (static_cast<NSUInteger>(width) != [tex width] ||
      static_cast<NSUInteger>(height) != [tex height]) return nullptr;

  // Get a host-readable, single-sample texture:
  //  - MSAA: resolve to a Shared single-sample texture.
  //  - non-MSAA already Shared (e.g. resolved earlier): read directly.
  //  - non-MSAA Private (the offscreen render-target case): blit-copy to Shared.
  // Both resolve/copy paths waitUntilCompleted, which also acts as the GPU sync
  // point after sokol's committed offscreen pass.
  id<MTLTexture> staged = nil;
  id<MTLTexture> read_tex;
  if ([tex sampleCount] > 1) {
    staged = metal_resolve_msaa(tex);
    read_tex = staged;
  } else if ([tex storageMode] == MTLStorageModeShared) {
    read_tex = tex;
  } else {
    staged = metal_copy_to_shared(tex);
    read_tex = staged;
  }
  if (!read_tex)
    return nullptr;

  size_t bpp = 4;
  size_t row_bytes = static_cast<size_t>(width) * bpp;
  auto *bgra = static_cast<uint8_t *>(
      malloc(row_bytes * static_cast<size_t>(height)));
  if (!bgra) {
#if !__has_feature(objc_arc)
    [staged release];
#endif
    return nullptr;
  }

  MTLRegion region = MTLRegionMake2D(0, 0,
                                     static_cast<NSUInteger>(width),
                                     static_cast<NSUInteger>(height));
  [read_tex getBytes:bgra
         bytesPerRow:row_bytes
          fromRegion:region
         mipmapLevel:0];
  // Read the format before releasing: read_tex aliases staged on the
  // blit/resolve paths, so messaging it after release is use-after-free.
  const MTLPixelFormat fmt = [read_tex pixelFormat];
#if !__has_feature(objc_arc)
  [staged release];
#endif

  // BGRA -> RGBA in-place, only for BGRA textures (render targets);
  // RGBA8 textures (load_texture_from_rgba) are already in order.
  if (fmt == MTLPixelFormatBGRA8Unorm || fmt == MTLPixelFormatBGRA8Unorm_sRGB) {
    size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
    for (size_t i = 0; i < total; i++) {
      size_t off = i * 4;
      uint8_t tmp = bgra[off];
      bgra[off] = bgra[off + 2];
      bgra[off + 2] = tmp;
    }
  }

  return bgra;
}

// Write RGBA pixel data to a PNG file using CoreGraphics/ImageIO.
static bool metal_write_png(const char *path, const uint8_t *rgba,
                            int width, int height) {
  size_t bpp = 4;
  size_t row_bytes = static_cast<size_t>(width) * bpp;

  CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
  CGContextRef ctx = CGBitmapContextCreate(
      const_cast<uint8_t *>(rgba),
      static_cast<size_t>(width), static_cast<size_t>(height),
      8, row_bytes, cs,
      kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
  CGColorSpaceRelease(cs);
  if (!ctx)
    return false;

  CGImageRef cg_img = CGBitmapContextCreateImage(ctx);
  CGContextRelease(ctx);
  if (!cg_img)
    return false;

  @autoreleasepool {
    NSString *ns_path = [NSString stringWithUTF8String:path];
    NSURL *url = [NSURL fileURLWithPath:ns_path];
    CGImageDestinationRef dest = CGImageDestinationCreateWithURL(
        (__bridge CFURLRef)url, kUTTypePNG, 1, NULL);
    if (!dest) {
      CGImageRelease(cg_img);
      return false;
    }
    CGImageDestinationAddImage(dest, cg_img, NULL);
    bool ok = CGImageDestinationFinalize(dest);
    CFRelease(dest);
    CGImageRelease(cg_img);
    return ok;
  }
}

// ── Extern C entry points called from drawing_helpers.h ──

extern "C" bool metal_capture_render_texture(uint32_t color_img_id,
                                             int width, int height,
                                             const char *path) {
  sg_image img = {color_img_id};
  uint8_t *rgba = metal_read_image_pixels(img, width, height);
  if (!rgba)
    return false;
  bool ok = metal_write_png(path, rgba, width, height);
  free(rgba);
  return ok;
}

extern "C" int metal_capture_render_texture_to_memory(
    uint32_t color_img_id, int width, int height,
    uint8_t **out_data, int *out_size) {
  if (width <= 0 || height <= 0 ||
      static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 4 > INT_MAX)
    return 0;
  sg_image img = {color_img_id};
  uint8_t *rgba = metal_read_image_pixels(img, width, height);
  if (!rgba)
    return 0;
  size_t data_size = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
  *out_data = rgba;
  *out_size = static_cast<int>(data_size);
  return 1;
}

extern "C" int metal_capture_render_texture_png_to_memory(
    uint32_t color_img_id, int width, int height,
    uint8_t **out_data, int *out_size) {
  uint8_t *rgba = nullptr;
  int rgba_size = 0;
  if (!metal_capture_render_texture_to_memory(color_img_id, width, height,
                                              &rgba, &rgba_size)) return 0;
  auto provider = CGDataProviderCreateWithData(nullptr, rgba, rgba_size, nullptr);
  auto colors = CGColorSpaceCreateDeviceRGB();
  auto image = CGImageCreate(width, height, 8, 32, static_cast<size_t>(width) * 4,
                            colors, kCGImageAlphaLast, provider, nullptr, false,
                            kCGRenderingIntentDefault);
  CGColorSpaceRelease(colors);
  CGDataProviderRelease(provider);
  if (!image) { free(rgba); return 0; }
  auto data = CFDataCreateMutable(nullptr, 0);
  auto destination = CGImageDestinationCreateWithData(data, kUTTypePNG, 1, nullptr);
  bool ok = false;
  if (destination) {
    CGImageDestinationAddImage(destination, image, nullptr);
    ok = CGImageDestinationFinalize(destination);
    CFRelease(destination);
  }
  CGImageRelease(image);
  free(rgba);
  const auto length = CFDataGetLength(data);
  if (!ok || length <= 0 || length > INT_MAX) { CFRelease(data); return 0; }
  auto bytes = static_cast<uint8_t *>(malloc(static_cast<size_t>(length)));
  if (!bytes) { CFRelease(data); return 0; }
  memcpy(bytes, CFDataGetBytePtr(data), static_cast<size_t>(length));
  CFRelease(data);
  *out_data = bytes;
  *out_size = static_cast<int>(length);
  return 1;
}

#include "metal_census_bridge.h"
#include "window_macos.h"


// ── Graphics census ──
//
// Metal's own allocatedSize for every live buffer and image in sokol-gfx's
// pools, sokol's uniform rings, and the window textures the last frame drew
// into. This lives here because the pools are private to the translation
// unit that compiles sokol, which is the consumer's problem today: an app
// that wants to know why the device holds 155 MB reads _sg itself and breaks
// whenever a sokol pin moves a field. A pin that moves one now breaks this
// file instead, at compile time, where the backend can fix it once.
//
// Live resources only. Sokol defers a destroyed resource's release past the
// frames in flight, so the device total can hold a few megabytes the census
// does not name for a frame or two after a resize; naming them would report
// buffers nothing can draw with.

static void metal_census_copy(char *dst, size_t size, const char *src) {
  if (!src)
    return;
  strncpy(dst, src, size - 1);
  dst[size - 1] = '\0';
}

static void metal_census_label(char *dst, size_t size, NSString *label) {
  if (label)
    metal_census_copy(dst, size, [label UTF8String]);
}

// The last frame's window textures, as numbers. See metal_note_swapchain.
static metal_census_entry g_window_textures[3];
static bool g_window_texture_present[3];

static void metal_note_window_texture(int at, int kind, const char *use,
                                      id<MTLTexture> texture) {
  g_window_texture_present[at] = texture != nil;
  if (!texture)
    return;
  metal_census_entry entry{};
  entry.kind = kind;
  entry.allocated_bytes = [texture allocatedSize];
  entry.width = static_cast<int>([texture width]);
  entry.height = static_cast<int>([texture height]);
  entry.sample_count = static_cast<int>([texture sampleCount]);
  metal_census_copy(entry.use, sizeof(entry.use), use);
  metal_census_label(entry.label, sizeof(entry.label), [texture label]);
  g_window_textures[at] = entry;
}

extern "C" void metal_note_swapchain(const void *current_drawable,
                                     const void *depth_stencil_texture,
                                     const void *msaa_color_texture) {
  id<CAMetalDrawable> drawable =
      (__bridge id<CAMetalDrawable>)current_drawable;
  metal_note_window_texture(0, METAL_CENSUS_WINDOW_DRAWABLE, "window drawable",
                            drawable ? drawable.texture : nil);
  metal_note_window_texture(1, METAL_CENSUS_WINDOW_DEPTH, "window depth",
                            (__bridge id<MTLTexture>)depth_stencil_texture);
  metal_note_window_texture(2, METAL_CENSUS_WINDOW_MSAA_COLOR,
                            "window msaa color",
                            (__bridge id<MTLTexture>)msaa_color_texture);
}

extern "C" metal_census_summary metal_graphics_census(
    void (*visit)(const metal_census_entry *entry, void *user), void *user) {
  metal_census_summary summary{};
  if (!_sg.valid || !_sg.mtl.device || !visit)
    return summary;
  summary.available = true;
  summary.device_allocated_bytes = [_sg.mtl.device currentAllocatedSize];
  summary.drawable_count =
      afterhours::graphics::window_macos_detail::current_drawable_count();

  for (int i = 1; i < _sg.pools.buffer_pool.size; i++) {
    const _sg_buffer_t *buf = &_sg.pools.buffers[i];
    if (buf->slot.state != SG_RESOURCESTATE_VALID)
      continue;
    for (int slot = 0; slot < buf->cmn.num_slots; slot++) {
      if (buf->mtl.buf[slot] == 0)
        continue;
      id<MTLBuffer> buffer = _sg_mtl_id(buf->mtl.buf[slot]);
      if (!buffer || (id)buffer == [NSNull null])
        continue;
      metal_census_entry entry{};
      entry.kind = METAL_CENSUS_BUFFER;
      entry.id = buf->slot.id;
      entry.slot = slot;
      entry.allocated_bytes = [buffer allocatedSize];
      entry.sample_count = 1;
      const sg_buffer_usage &use = buf->cmn.usage;
      metal_census_copy(entry.use, sizeof(entry.use),
                        use.vertex_buffer  ? "vertex buffer"
                        : use.index_buffer ? "index buffer"
                        : use.storage_buffer ? "storage buffer"
                                             : "buffer");
      metal_census_label(entry.label, sizeof(entry.label), [buffer label]);
      visit(&entry, user);
    }
  }

  for (int i = 1; i < _sg.pools.image_pool.size; i++) {
    const _sg_image_t *img = &_sg.pools.images[i];
    if (img->slot.state != SG_RESOURCESTATE_VALID)
      continue;
    for (int slot = 0; slot < img->cmn.num_slots; slot++) {
      if (img->mtl.tex[slot] == 0)
        continue;
      id<MTLTexture> texture = _sg_mtl_id(img->mtl.tex[slot]);
      if (!texture || (id)texture == [NSNull null])
        continue;
      metal_census_entry entry{};
      entry.kind = METAL_CENSUS_IMAGE;
      entry.id = img->slot.id;
      entry.slot = slot;
      entry.allocated_bytes = [texture allocatedSize];
      entry.width = img->cmn.width;
      entry.height = img->cmn.height;
      entry.sample_count = img->cmn.sample_count;
      const sg_image_usage &use = img->cmn.usage;
      metal_census_copy(
          entry.use, sizeof(entry.use),
          use.depth_stencil_attachment ? "depth attachment"
          : use.color_attachment       ? "color attachment"
          : use.resolve_attachment     ? "resolve attachment"
          : use.storage_image          ? "storage image"
                                       : "texture");
      metal_census_label(entry.label, sizeof(entry.label), [texture label]);
      visit(&entry, user);
    }
  }

  for (int i = 0; i < SG_NUM_INFLIGHT_FRAMES; i++) {
    id<MTLBuffer> buffer = _sg.mtl.uniform_buffers[i];
    if (!buffer)
      continue;
    metal_census_entry entry{};
    entry.kind = METAL_CENSUS_UNIFORM_BUFFER;
    entry.slot = i;
    entry.allocated_bytes = [buffer allocatedSize];
    entry.sample_count = 1;
    metal_census_copy(entry.use, sizeof(entry.use), "uniform ring");
    metal_census_label(entry.label, sizeof(entry.label), [buffer label]);
    visit(&entry, user);
  }

  for (int i = 0; i < 3; i++)
    if (g_window_texture_present[i])
      visit(&g_window_textures[i], user);
  return summary;
}

// Create the system default Metal device for headless (windowless) rendering,
// where there is no sokol_app to hand us one. Returned as a retained void* fed
// to sg_setup via sg_desc.environment.metal.device. Never released: the device
// lives for the whole (short-lived) headless process. Returns nullptr if Metal
// is unavailable (no GPU).
extern "C" const void *metal_create_system_device(void) {
  id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
  if (!dev)
    return nullptr;
  return (__bridge_retained const void *)dev;
}

static bool g_first_frame_early_drawn = false;
static int g_first_frame_early_draw_count = 0;
static int g_first_frame_early_attempt_count = 0;
static id g_first_frame_observer_will = nil;
static id g_first_frame_observer_did = nil;

extern "C" bool metal_should_draw_first_frame_early(bool has_view,
                                                    bool already_drawn) {
  return has_view && !already_drawn;
}

extern "C" int metal_first_frame_early_draw_count(void) {
  return g_first_frame_early_draw_count;
}

extern "C" int metal_first_frame_early_attempt_count(void) {
  return g_first_frame_early_attempt_count;
}

extern "C" void metal_reset_first_frame_early_draw(void) {
  g_first_frame_early_drawn = false;
  g_first_frame_early_draw_count = 0;
  g_first_frame_early_attempt_count = 0;
}

static void metal_draw_first_frame_early(void) {
  ++g_first_frame_early_attempt_count;
  NSWindow *window = [NSApp mainWindow] ?: [NSApp keyWindow];
  if (!window && [[NSApp windows] count] > 0)
    window = [[NSApp windows] firstObject];
  NSView *view = window ? [window contentView] : nil;
  if (!metal_should_draw_first_frame_early(view != nil,
                                           g_first_frame_early_drawn))
    return;
  g_first_frame_early_drawn = true;
  ++g_first_frame_early_draw_count;
  [view drawRect:[view bounds]];
}

extern "C" void metal_install_first_frame_early_draw(void) {
  if (g_first_frame_observer_will != nil)
    return;
  g_first_frame_observer_will = [[NSNotificationCenter defaultCenter]
      addObserverForName:NSApplicationWillFinishLaunchingNotification
                  object:nil
                   queue:nil
              usingBlock:^(NSNotification *) {
                if (g_first_frame_observer_did != nil)
                  return;
                g_first_frame_observer_did =
                    [[NSNotificationCenter defaultCenter]
                        addObserverForName:
                            NSApplicationDidFinishLaunchingNotification
                                    object:nil
                                     queue:nil
                                usingBlock:^(NSNotification *) {
                                  metal_draw_first_frame_early();
                                }];
              }];
}

#endif // AFTER_HOURS_USE_METAL
