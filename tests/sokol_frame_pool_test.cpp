// The frame owns an autorelease pool (hanabi #145).
//
// A probe object autoreleased inside a frame must be alive for the frame and
// gone at its end. Counting deallocs is the whole instrument: before this,
// nothing drained a render loop's pool, so the Metal objects sg_begin_pass
// autoreleases lived for the process and a probe would simply never die.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include <cmath>
#include <cstdio>
#include <string>

#if defined(__APPLE__)
#import <Foundation/Foundation.h>
static int deallocs = 0;
@interface AHFramePoolProbe : NSObject
@end
@implementation AHFramePoolProbe
- (void)dealloc {
  ++deallocs;
  [super dealloc];
}
@end
static void autorelease_probe() { (void)[[AHFramePoolProbe alloc] autorelease]; }
#else
static int deallocs = 0;
static void autorelease_probe() {}
#endif

namespace g = afterhours::graphics;
using afterhours::Color;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

static bool pixel_is(const afterhours::RGBACapture &shot, int x, int y,
                     int r, int gr, int b) {
  const std::size_t i = (static_cast<std::size_t>(y) * shot.width + x) * 4;
  return i + 2 < shot.pixels.size() &&
         std::abs(static_cast<int>(shot.pixels[i]) - r) <= 4 &&
         std::abs(static_cast<int>(shot.pixels[i + 1]) - gr) <= 4 &&
         std::abs(static_cast<int>(shot.pixels[i + 2]) - b) <= 4;
}

int main() {
  g::Config config;
  config.display = g::DisplayMode::Headless;
  config.width = 64;
  config.height = 64;
  config.title = "frame pool";
  if (!g::init(config)) {
    std::printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }

  // An end with no frame used to reach sg_commit with no command buffer.
  g::end_drawing();
  g::end_frame();
  check(deallocs == 0, "an unbalanced end is a no-op");

  g::begin_frame();
  autorelease_probe();
  afterhours::draw_rectangle(RectangleType{0, 0, 64, 64}, Color{255, 0, 0, 255});
  check(deallocs == 0, "the pool holds for the whole frame");
  g::end_frame();
  check(deallocs == 1, "and drains at the end of it");

  // Nested begin: one frame, one pool, and the second end has nothing to do.
  g::begin_drawing();
  g::begin_drawing();
  g::begin_frame();
  autorelease_probe();
  afterhours::draw_rectangle(RectangleType{0, 0, 64, 64}, Color{255, 0, 0, 255});
  g::end_drawing();
  check(deallocs == 2, "a nested begin does not strand a second pool");
  g::end_drawing();
  check(deallocs == 2, "and its extra end is a no-op");

  // The shape that makes this a flag and not a count: a texture pass in the
  // middle, then begin_drawing again to get the frame's target back, with one
  // end for both begins.
  auto child = afterhours::load_render_texture(16, 16);
  g::begin_frame();
  autorelease_probe();
  afterhours::draw_rectangle(RectangleType{0, 0, 64, 64}, Color{255, 0, 0, 255});
  afterhours::begin_texture_mode(child);
  afterhours::draw_rectangle(RectangleType{0, 0, 16, 16}, Color{0, 0, 255, 255});
  afterhours::end_texture_mode();
  g::begin_drawing();
  check(deallocs == 2, "resuming the frame does not drain it early");
  afterhours::draw_rectangle(RectangleType{32, 0, 32, 64}, Color{0, 255, 0, 255});
  g::end_frame();
  check(deallocs == 3, "the resumed frame drains once");
  const auto shot = afterhours::capture_render_texture_rgba(g::get_render_texture());
  check(shot.has_value(), "the frame reads back");
  if (shot) {
    check(pixel_is(*shot, 8, 32, 255, 0, 0), "work before the texture pass landed");
    // Not the resumed rect: sokol_gl uploads a context's vertices once per
    // sg_commit, so a second pass through the same context in one frame did
    // not land before this change either. That is a multi-pass limit, not the
    // pool's to fix, and asserting it here would pin either answer.
  }
  // A texture pass opened outside a frame, ended the old way.
  afterhours::begin_texture_mode(child);
  afterhours::draw_rectangle(RectangleType{0, 0, 16, 16}, Color{0, 0, 255, 255});
  g::end_drawing();
  check(!g::metal_detail::g_pass_active, "a stray texture pass still closes");
  afterhours::unload_render_texture(child);

  // The leak was per frame, so the check is too.
  for (int i = 0; i < 240; ++i) {
    g::begin_frame();
    autorelease_probe();
    autorelease_probe();
    afterhours::draw_rectangle(RectangleType{0, 0, 64, 64},
                               Color{0, 0, 255, 255});
    g::end_frame();
  }
  check(deallocs == 3 + 480, "240 frames leave nothing behind");

  g::shutdown();
  std::printf("sokol_frame_pool_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}
