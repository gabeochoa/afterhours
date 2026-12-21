// sokol_msaa_run_test.cpp
// Hanabi #92, the windowed half: RunConfig::msaa_samples reaches the thing
// run() presents, and the pipelines cached along the way know which sample
// count they were made for.
//
// No arguments (what CI runs): the headless run at 4x -- coverage pixels in
// the capture, a plain render texture still 1x, the same blend state in a
// 4x and a 1x pass, and a blur written into both shapes of destination.
// Metal aborts on a pipeline whose sample count is not the pass's, so the
// last two are the check and not a formality.
//
//   sokol_msaa_run_test --windowed <samples> <dir>
//
// opens a real window, draws the marks #92 is about, read the presented
// drawable back, resizes and read it again, writing window.ppm and
// resized.ppm plus a status file for each. The view is told its drawable is
// not framebuffer-only first, which is the test's doing and not the
// library's: that costs tile memory in an app that never photographs
// itself. What comes back is MTKView's resolve, so coverage pixels in it
// are the swapchain's and nobody else's.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif
#if defined(__APPLE__) && !defined(AFTER_HOURS_USE_METAL)
// The macOS window helpers (set_window_size, live-resize draw) hang off this
// spelling, not USE_SOKOL.
#define AFTER_HOURS_USE_METAL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#if defined(__APPLE__)
#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <MetalKit/MetalKit.h>
#endif

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unistd.h>
#include <string>
#include <vector>

namespace g = afterhours::graphics;
using afterhours::Color;

static int checks = 0, failures = 0;
static void check(bool cond, const char *what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::fprintf(stderr, "  FAIL: %s\n", what);
  }
}

static const Color BLACK{0, 0, 0, 255};
static const Color WHITE{255, 255, 255, 255};

// Small ink at the sizes the gap measured -- a radio ring, dots, a bang, a
// chevron, an open arc -- plus diagonals long enough to count coverage on.
// Black and white only, so any intermediate pixel in a capture is coverage
// and nothing else.
static void draw_marks(float w, float h) {
  afterhours::draw_rectangle(RectangleType{0, 0, w, h}, BLACK);
  for (int i = 0; i < 9; i++) {
    const float y = 40.f + static_cast<float>(i) * 18.f;
    afterhours::draw_ring(60.f, y, 4.5f, 5.5f, 32, WHITE);
    afterhours::draw_circle_filled(60.f, y, 2.5f, WHITE);
    afterhours::draw_circle_filled(100.f, y, 4.f, WHITE);
    afterhours::draw_ring_segment(140.f, y, 4.f, 6.f, 30.f, 300.f, 24, WHITE);
    afterhours::draw_line_ex(Vector2Type{175.f, y - 4.f},
                             Vector2Type{183.f, y}, 1.5f, WHITE);
    afterhours::draw_line_ex(Vector2Type{183.f, y},
                             Vector2Type{175.f, y + 4.f}, 1.5f, WHITE);
    afterhours::draw_line_ex(Vector2Type{215.f, y - 5.f},
                             Vector2Type{225.f, y + 5.f}, 1.5f, WHITE);
    afterhours::draw_line_ex(Vector2Type{225.f, y - 5.f},
                             Vector2Type{215.f, y + 5.f}, 1.5f, WHITE);
  }
  afterhours::draw_ring(360.f, 110.f, 57.f, 60.f, 64, WHITE);
  afterhours::draw_circle_filled(360.f, 110.f, 26.f, WHITE);
  for (int i = 0; i < 6; i++)
    afterhours::draw_line_ex(
        Vector2Type{260.f + static_cast<float>(i) * 24.f, 390.f},
        Vector2Type{440.f, 210.f + static_cast<float>(i) * 24.f}, 2.f, WHITE);
  afterhours::draw_triangle(Vector2Type{470.f, 380.f},
                            Vector2Type{610.f, 220.f},
                            Vector2Type{610.f, 380.f}, WHITE);
  afterhours::draw_rectangle_rounded(RectangleType{470.f, 40.f, 140.f, 56.f},
                                     0.5f, 16, WHITE);
}

static int intermediate(const std::vector<uint8_t> &px) {
  int n = 0;
  for (size_t i = 0; i + 3 < px.size(); i += 4)
    if (px[i] > 16 && px[i] < 239)
      n++;
  return n;
}

// One additive quad in whatever pass is open, back to Alpha before leaving so
// the next pass really does ask for the state again.
static void additive_quad() {
  afterhours::set_blend_mode(afterhours::blend::Mode::Additive);
  afterhours::draw_rectangle(RectangleType{4, 4, 24, 24},
                             Color{120, 120, 120, 255});
  afterhours::set_blend_mode(afterhours::blend::Mode::Alpha);
}

static int headless_run() {
  check(g::normalize_msaa_samples(0) == 1 && g::normalize_msaa_samples(1) == 1 &&
            g::normalize_msaa_samples(2) == 2 &&
            g::normalize_msaa_samples(3) == 4 &&
            g::normalize_msaa_samples(4) == 4 &&
            g::normalize_msaa_samples(16) == 8,
        "sample counts snap to 1/2/4/8");
  check(g::RunConfig{}.msaa_samples == 1,
        "run() is 1x until the app asks, as Config already was");

  int frames = 0;
  g::RunConfig cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 128;
  cfg.height = 128;
  cfg.title = "msaa run test";
  cfg.msaa_samples = 4;
  cfg.frame = [&] {
    if (++frames > 1) {
      g::request_quit();
      return;
    }
    auto &frame_rt = g::get_render_texture();
    check(frame_rt.sample_count == 4 && frame_rt.resolve_img_id != 0,
          "the headless target takes RunConfig's count and a resolve image");

    g::begin_frame();
    afterhours::draw_rectangle(RectangleType{0, 0, 128, 128}, BLACK);
    afterhours::draw_triangle(Vector2Type{0, 0}, Vector2Type{128, 128},
                              Vector2Type{0, 128}, WHITE);
    additive_quad();
    g::end_frame();
    const auto shot = afterhours::capture_render_texture_rgba(frame_rt);
    check(shot.has_value(), "capture of a 4x run succeeds");
    if (shot) {
      const int mid = intermediate(shot->pixels);
      std::printf("headless 4x run: %d coverage pixels\n", mid);
      check(mid >= 32, "the diagonal carries partial coverage");
    }

    auto plain = afterhours::load_render_texture(64, 64);
    check(plain.sample_count == 1 && plain.resolve_img_id == 0,
          "a plain render texture stays 1x beside a 4x frame");
    auto msaa = afterhours::load_msaa_render_texture(64, 64, 4);
    check(afterhours::load_render_texture_with_samples(8, 8, 3).sample_count == 4,
          "a target's count snaps the same way");

    // The same blend state, 1x after 4x and 4x after 1x. The additive quad
    // is itself intermediate grey, so the counts are compared, not pinned.
    int coverage[3] = {-1, -1, -1};
    int pass = 0;
    for (auto *rt : {&plain, &msaa, &plain}) {
      afterhours::begin_texture_mode(*rt);
      afterhours::draw_rectangle(RectangleType{0, 0, 64, 64}, BLACK);
      afterhours::draw_triangle(Vector2Type{0, 0}, Vector2Type{64, 64},
                                Vector2Type{0, 64}, WHITE);
      additive_quad();
      afterhours::end_texture_mode();
      const auto px = afterhours::capture_render_texture_rgba(*rt);
      check(px.has_value(), "each pass reads back");
      if (px)
        coverage[pass] = intermediate(px->pixels);
      pass++;
    }
    std::printf("blend passes: 1x=%d 4x=%d 1x again=%d\n", coverage[0],
                coverage[1], coverage[2]);
    check(coverage[1] > coverage[0] + 16,
          "the 4x pass drew with a 4x pipeline, not the 1x one cached first");
    check(coverage[2] == coverage[0],
          "coming back to 1x draws exactly what 1x drew before");

    // A blur into 1x scratch and back into 4x, in that order: the pipeline
    // the first destination made is not the second one's.
    afterhours::begin_texture_mode(plain);
    check(afterhours::blur_render_texture(msaa, plain, 0.01f, 0.f),
          "blur into a 1x destination");
    afterhours::end_texture_mode();
    afterhours::begin_texture_mode(msaa);
    check(afterhours::blur_render_texture(plain, msaa, 0.f, 0.01f),
          "blur back into a 4x destination");
    afterhours::end_texture_mode();
    const auto blurred = afterhours::capture_render_texture_rgba(msaa);
    check(blurred.has_value() && intermediate(blurred->pixels) > 0,
          "the blurred 4x target reads back through its resolve image");

    // Resize keeps the count: the replacement target is made from the old
    // one's, and the capture follows it.
    check(g::resize_render_target(96, 80, 1), "headless resize applies");
    g::begin_frame();
    afterhours::draw_rectangle(RectangleType{0, 0, 96, 80}, BLACK);
    afterhours::draw_triangle(Vector2Type{0, 0}, Vector2Type{96, 80},
                              Vector2Type{0, 80}, WHITE);
    g::end_frame();
    auto &resized = g::get_render_texture();
    check(resized.width == 96 && resized.height == 80 &&
              resized.sample_count == 4 && resized.resolve_img_id != 0,
          "the resized target is still 4x with a resolve image");
    const auto after = afterhours::capture_render_texture_rgba(resized);
    check(after.has_value() && intermediate(after->pixels) >= 24,
          "coverage survives the resize");

    afterhours::unload_render_texture(msaa);
    afterhours::unload_render_texture(plain);
  };
  g::run(cfg);
  check(frames >= 1, "the headless run ran");
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}

struct DrawableShot {
  int width = 0, height = 0, coverage = -1;
  long view_samples = 0;
};

// The presented drawable, copied to shared memory on sokol's own queue so
// the blit is ordered after the frame that filled it.
static DrawableShot capture_drawable(const std::filesystem::path &path) {
  DrawableShot shot;
#if defined(__APPLE__)
  NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
  MTKView *view = (MTKView *)[window contentView];
  id<CAMetalDrawable> drawable = [view currentDrawable];
  if (!drawable)
    return shot;
  id<MTLTexture> src = [drawable texture];
  shot.width = static_cast<int>([src width]);
  shot.height = static_cast<int>([src height]);
  shot.view_samples = static_cast<long>([view sampleCount]);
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
  std::vector<uint8_t> bgra(static_cast<size_t>(shot.width) * shot.height * 4);
  [shared getBytes:bgra.data()
       bytesPerRow:static_cast<NSUInteger>(shot.width) * 4
        fromRegion:MTLRegionMake2D(0, 0, [src width], [src height])
       mipmapLevel:0];
  shot.coverage = intermediate(bgra);
  std::ofstream out(path, std::ios::binary);
  out << "P6\n" << shot.width << ' ' << shot.height << "\n255\n";
  for (size_t i = 0; i + 3 < bgra.size(); i += 4) {
    const char rgb[3] = {static_cast<char>(bgra[i + 2]),
                         static_cast<char>(bgra[i + 1]),
                         static_cast<char>(bgra[i])};
    out.write(rgb, 3);
  }
#else
  (void)path;
#endif
  return shot;
}

static void write_status(const std::filesystem::path &path, int plain_samples,
                         const DrawableShot &shot) {
  std::ofstream out(path);
  out << "samples=" << sapp_sample_count() << "\nplain=" << plain_samples
      << "\nw=" << g::get_screen_width() << "\nh=" << g::get_screen_height()
      << "\ndpi=" << sapp_dpi_scale() << "\ndrawable=" << shot.width << 'x'
      << shot.height << "\nview_samples=" << shot.view_samples
      << "\ncoverage=" << shot.coverage << "\n";
  std::printf("%s: samples=%d plain=%d %dx%d dpi=%g drawable=%dx%d "
              "view_samples=%ld coverage=%d\n",
              path.filename().string().c_str(), sapp_sample_count(),
              plain_samples, g::get_screen_width(), g::get_screen_height(),
              static_cast<double>(sapp_dpi_scale()), shot.width, shot.height,
              shot.view_samples, shot.coverage);
}

static int windowed_run(int samples, const std::filesystem::path &dir) {
  std::filesystem::create_directories(dir);
  const int want = g::normalize_msaa_samples(samples);
  int frames = 0, plain_samples = 0, stage = 0, stage_frames = 0;
  bool checked = false;
  g::RunConfig cfg;
  cfg.width = 640;
  cfg.height = 420;
  cfg.title = "afterhours msaa probe";
  cfg.msaa_samples = samples;
  cfg.init = [] {
#if defined(__APPLE__)
    NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
    [(MTKView *)[window contentView] setFramebufferOnly:NO];
    [NSApp activateIgnoringOtherApps:YES];
    [window makeKeyAndOrderFront:nil];
#endif
  };
  cfg.frame = [&] {
    frames++;
    stage_frames++;
    if (!checked) {
      checked = true;
      auto plain = afterhours::load_render_texture(32, 32);
      plain_samples = plain.sample_count;
      check(sapp_sample_count() == want,
            "the swapchain got the count run() was asked for");
      check(plain_samples == 1,
            "a plain render texture stays 1x beside that swapchain");
      // Drawn before the first presented frame, in the other shape of pass,
      // so a pipeline borrowed across sample counts aborts here and not in
      // an app.
      afterhours::begin_texture_mode(plain);
      afterhours::draw_rectangle(RectangleType{0, 0, 32, 32}, BLACK);
      additive_quad();
      afterhours::end_texture_mode();
      afterhours::unload_render_texture(plain);
    }
    g::begin_drawing();
    draw_marks(static_cast<float>(g::get_screen_width()),
               static_cast<float>(g::get_screen_height()));
    g::end_drawing();

    const bool timed_out = stage_frames > 60 * 30;
    if (stage == 0 && frames >= 30) {
      const auto shot = capture_drawable(dir / "window.ppm");
      write_status(dir / "ready.txt", plain_samples, shot);
      check(shot.view_samples == want, "MTKView carries the same count");
      check(want == 1 ? shot.coverage == 0 : shot.coverage > 500,
            want == 1 ? "a 1x window has binary edges"
                      : "the presented window carries partial coverage");
      g::set_window_size(520, 340);
      stage = 1;
      stage_frames = 0;
    } else if (stage == 1 && g::get_screen_width() == 520 &&
               stage_frames > 30) {
      const auto shot = capture_drawable(dir / "resized.ppm");
      write_status(dir / "resized.txt", plain_samples, shot);
      check(shot.view_samples == want && sapp_sample_count() == want,
            "the count survives a resize");
      check(want == 1 ? shot.coverage == 0 : shot.coverage > 500,
            "and so do the edges it makes");
      stage = 2;
    } else if (timed_out) {
      check(false, "the window reached the size it was told to be");
      stage = 2;
    }
    if (stage == 2) {
      // NSApp terminate exits 0 whatever happened in here, so the verdict
      // is said -- and failed -- before asking it to quit.
      std::printf("%d/%d checks passed (%d frames)\n", checks - failures,
                  checks, frames);
      std::fflush(stdout);
      if (failures)
        _exit(1);
      g::request_quit();
      stage = 3;
    }
  };
  g::run(cfg);
  std::printf("%d/%d checks passed (%d frames)\n", checks - failures, checks,
              frames);
  return failures ? 1 : 0;
}

int main(int argc, char **argv) {
  if (argc >= 4 && std::string(argv[1]) == "--windowed")
    return windowed_run(std::atoi(argv[2]), argv[3]);
  return headless_run();
}
