// graphics::flush_deleted_resources (hanabi #212).
//
// The bulk loop is the point. Sokol's Metal id pool is sized from the resource
// pools -- a few thousand slots -- and a dynamic texture defers three of them,
// so a few thousand create/destroy pairs with no frame between them assert
// inside sokol. Flushing every 128 is what a bulk reload would do.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include <array>
#include <cstdio>
#include <string>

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

int main() {
  check(!g::flush_deleted_resources(), "no GPU yet, nothing flushed");

  g::Config config;
  config.display = g::DisplayMode::Headless;
  config.width = 64;
  config.height = 64;
  config.title = "flush deleted";
  if (!g::init(config)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
#ifdef AFTER_HOURS_SOKOL
  sg_enable_stats();
#endif
  std::array<std::uint8_t, 4 * 4 * 4> pixels{};
  pixels.fill(255);

  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 64, 64}, Color{255, 0, 0, 255});
  g::end_frame();
  const int frames = g::get_frame_count();
#ifdef AFTER_HOURS_SOKOL
  const double simulated = g::get_time();
#endif

  for (int i = 0; i < 32; ++i) {
    TextureType texture = afterhours::load_texture_from_rgba(pixels.data(), 4, 4);
    check(texture.width == 4, "texture created");
    afterhours::unload_texture(texture);
  }
  check(g::flush_deleted_resources(), "the deferred queue drains between frames");
#ifdef AFTER_HOURS_SOKOL
  // Sokol's own count, from the commit that collected them: a flush that ran
  // one pass too few would leave these in the queue and say true anyway.
  const auto collected = sg_query_stats().prev_frame.metal.idpool.num_garbage_collected;
  std::printf("garbage collected by the flush: %u\n", collected);
  check(collected >= 64, "and sokol collected what was destroyed");
  check(g::get_time() == simulated, "a flush is not a frame of simulated time");
#endif
  check(g::get_frame_count() == frames, "nor a frame in the count");

  const auto shot = afterhours::capture_render_texture_rgba(g::get_render_texture());
  check(shot.has_value() && shot->pixels.size() >= 4 && shot->pixels[0] > 250 &&
            shot->pixels[1] < 5,
        "the target's colour survives the empty passes");

  check(g::flush_deleted_resources(), "flushing an empty queue is fine");

#ifdef AFTER_HOURS_SOKOL
  g::begin_frame();
  check(!g::flush_deleted_resources(), "an open pass refuses");
  afterhours::draw_rectangle(RectangleType{0, 0, 64, 64}, Color{0, 255, 0, 255});
  g::end_frame();

  auto child = afterhours::load_render_texture(16, 16);
  afterhours::begin_texture_mode(child);
  afterhours::draw_rectangle(RectangleType{0, 0, 16, 16}, Color{0, 0, 255, 255});
  afterhours::end_texture_mode();
  check(!g::flush_deleted_resources(),
        "uncommitted work refuses rather than being committed under the caller");
  g::end_drawing();
  afterhours::unload_render_texture(child);
  check(g::flush_deleted_resources(), "and flushes once it is committed");
#endif

  int made = 0;
  for (int i = 0; i < 3000; ++i) {
    TextureType texture = afterhours::load_texture_from_rgba(pixels.data(), 4, 4);
    if (texture.width == 4)
      ++made;
    afterhours::unload_texture(texture);
    if (i % 128 == 127 && !g::flush_deleted_resources())
      break;
  }
  check(made == 3000, "3000 create/destroy pairs with no frame between them");
  check(g::flush_deleted_resources(), "the last of them drains");

  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 64, 64}, Color{0, 0, 255, 255});
  g::end_frame();
  const auto after = afterhours::capture_render_texture_rgba(g::get_render_texture());
  check(after.has_value() && after->pixels.size() >= 4 && after->pixels[2] > 250,
        "drawing still works afterwards");

  g::shutdown();
  check(!g::flush_deleted_resources(), "and not after shutdown");
  std::printf("flush_deleted_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}
