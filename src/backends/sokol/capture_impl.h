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

#include <chrono>
#include <cstdint>
#include <mutex>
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
static uint8_t *metal_read_texture_pixels(id<MTLTexture> tex);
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
  if (!tex || static_cast<NSUInteger>(width) != [tex width] ||
      static_cast<NSUInteger>(height) != [tex height])
    return nullptr;
  return metal_read_texture_pixels(tex);
}

static uint8_t *metal_read_texture_pixels(id<MTLTexture> tex) {
  const int width = static_cast<int>([tex width]);
  const int height = static_cast<int>([tex height]);
  if (width <= 0 || height <= 0)
    return nullptr;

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

// ── The last presented drawable ─────────────────────────────────────────
//
// The backend is the only party that knows when a frame reached the
// screen, so it keeps the drawable instead of an app swizzling
// CAMetalLayer and reaching for sokol's command queue. The handler is
// registered on every drawable the backend is handed, capture or not, so
// the count is always true; retaining one, and clearing framebufferOnly,
// only happen while capture is on.
namespace {
struct PresentedState {
  std::mutex mutex;
  bool enabled = false;
  id<CAMetalDrawable> presented = nil;
  const void *last_noted = nullptr;
  std::uint64_t count = 0;
  double presented_at = 0.0;
};
PresentedState &presented_state() {
  static PresentedState state;
  return state;
}
void release_drawable(id<CAMetalDrawable> drawable) {
#if !__has_feature(objc_arc)
  [drawable release];
#else
  (void)drawable;
#endif
}
id<CAMetalDrawable> retain_drawable(id<CAMetalDrawable> drawable) {
#if !__has_feature(objc_arc)
  return [drawable retain];
#else
  return drawable;
#endif
}
CAMetalLayer *presented_layer() {
  // sapp_macos_get_window asserts on an app that does not exist yet, which
  // is exactly when a host turns capture on.
  if (!sapp_isvalid())
    return nil;
  NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
  CALayer *layer = window ? [[window contentView] layer] : nil;
  return [layer isKindOfClass:[CAMetalLayer class]] ? (CAMetalLayer *)layer
                                                     : nil;
}
} // namespace

extern "C" void metal_presented_capture_enable(bool enabled) {
  auto &state = presented_state();
  id<CAMetalDrawable> dropped = nil;
  {
    std::lock_guard<std::mutex> lock(state.mutex);
    state.enabled = enabled;
    if (!enabled) {
      dropped = state.presented;
      state.presented = nil;
    }
  }
  release_drawable(dropped);
  if (CAMetalLayer *layer = presented_layer())
    layer.framebufferOnly = enabled ? NO : YES;
}

// Before the drawable is acquired: framebufferOnly decides what the
// drawable's texture may be used for when the layer makes it, so clearing
// it afterwards leaves the frame in hand unreadable.
extern "C" void metal_presented_capture_prepare(void) {
  auto &state = presented_state();
  bool enabled;
  {
    std::lock_guard<std::mutex> lock(state.mutex);
    enabled = state.enabled;
  }
  if (enabled)
    if (CAMetalLayer *layer = presented_layer())
      layer.framebufferOnly = NO;
}

extern "C" void metal_note_drawable(const void *drawable_ptr) {
  if (!drawable_ptr)
    return;
  auto &state = presented_state();
  {
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.last_noted == drawable_ptr)
      return;
    state.last_noted = drawable_ptr;
  }
  id<CAMetalDrawable> drawable = (__bridge id<CAMetalDrawable>)drawable_ptr;
  [drawable addPresentedHandler:^(id<MTLDrawable> shown) {
    auto &s = presented_state();
    id<CAMetalDrawable> dropped = nil;
    {
      std::lock_guard<std::mutex> lock(s.mutex);
      ++s.count;
      s.presented_at =
          std::chrono::duration<double>(
              std::chrono::steady_clock::now().time_since_epoch())
              .count();
      if (s.enabled) {
        dropped = s.presented;
        s.presented = retain_drawable((id<CAMetalDrawable>)shown);
      }
    }
    release_drawable(dropped);
  }];
}

extern "C" std::uint64_t metal_presented_count(void) {
  auto &state = presented_state();
  std::lock_guard<std::mutex> lock(state.mutex);
  return state.count;
}

extern "C" int metal_presented_pixels(std::uint8_t **out, int *width,
                                      int *height, std::uint64_t *count,
                                      double *presented_at) {
  auto &state = presented_state();
  id<CAMetalDrawable> drawable = nil;
  {
    std::lock_guard<std::mutex> lock(state.mutex);
    drawable = retain_drawable(state.presented);
    *count = state.count;
    *presented_at = state.presented_at;
  }
  if (!drawable)
    return 0;
  id<MTLTexture> tex = [drawable texture];
  *width = static_cast<int>([tex width]);
  *height = static_cast<int>([tex height]);
  // Blit to a shared texture and wait, the readback path every other
  // capture takes. The drawable is BGRA; callers should not have to know.
  *out = metal_read_texture_pixels(tex);
  release_drawable(drawable);
  return *out ? 1 : 0;
}

extern "C" bool metal_write_rgba_png(const char *path,
                                     const std::uint8_t *rgba, int width,
                                     int height) {
  return metal_write_png(path, rgba, width, height);
}

#include "window_macos.h"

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
