// Tiny buffers, so the tail-after-overflow case fits in a test.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/low_level_draw.h>

#include <cstdio>
#include <filesystem>

namespace g = afterhours::graphics;
using afterhours::Color;

static int checks = 0;
static int failures = 0;

static void check(bool condition, const char *message) {
  ++checks;
  if (condition)
    return;
  ++failures;
  std::fprintf(stderr, "FAIL: %s\n", message);
}

static Color pixel(int x, int y) {
  const auto capture =
      afterhours::capture_render_texture_rgba(g::get_render_texture());
  if (!capture)
    return {};
  const std::size_t at =
      (static_cast<std::size_t>(y) * capture->width + x) * 4;
  return Color{capture->pixels[at], capture->pixels[at + 1],
               capture->pixels[at + 2], capture->pixels[at + 3]};
}

static bool is(Color got, Color want) {
  const auto near = [](int a, int b) { return a > b - 8 && a < b + 8; };
  return near(got.r, want.r) && near(got.g, want.g) && near(got.b, want.b);
}

static constexpr Color red{255, 0, 0, 255};
static constexpr Color green{0, 255, 0, 255};
static constexpr Color blue{0, 0, 255, 255};
static void fill(Color c) { afterhours::draw_rectangle({0, 0, 128, 96}, c); }
static void tail(Color c) { afterhours::draw_rectangle({44, 34, 40, 28}, c); }
static void spend_the_buffer() {
  for (int i = 0; i < 300; i++)
    afterhours::draw_rectangle({0, 0, 4, 4}, Color{40, 40, 90, 255});
}

int main() {
  g::Config config;
  config.display = g::DisplayMode::Headless;
  config.width = 128;
  config.height = 96;
  config.title = "draw buffer test";
  config.draw_buffer_vertices = 512;
  config.draw_buffer_commands = 64;
  if (!g::init(config)) {
    std::printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }

  g::begin_frame();
  fill(red);
  spend_the_buffer();
  tail(green);
  g::end_frame();
  const auto big = g::frame_draw_stats();
  check(is(pixel(64, 48), green),
        "the tail of a big frame is present");
  check(big.vertices > 512, "the frame drew more than one buffer holds");
  check(big.flushes >= 2, "it was flushed to make room, more than once");
  check(big.segments > big.flushes, "and the last segment ended the frame");
  check(!big.any_error(), "nothing overran");
  check(big.max_vertices == 512 && big.max_commands == 64,
        "the configured sizes are what the stats report");

  g::begin_frame();
  spend_the_buffer();
  tail(blue);
  g::end_frame();
  check(is(pixel(64, 48), blue),
        "the next big frame draws its tail too");
  check(!g::frame_draw_stats().any_error(), "still nothing overran");

  g::begin_frame();
  fill(Color{10, 10, 10, 255});
  g::end_frame();
  const auto small = g::frame_draw_stats();
  check(small.vertices == 6 && small.segments == 1 && small.flushes == 0,
        "a small frame reports itself");

  g::begin_frame();
  fill(red);
  for (int i = 0; i < 200; i++) {
    afterhours::begin_scissor_mode(0, 0, 128, 96);
    afterhours::draw_rectangle({0, 0, 4, 4}, Color{40, 40, 90, 255});
  }
  afterhours::end_scissor_mode();
  tail(green);
  g::end_frame();
  check(is(pixel(64, 48), green),
        "a frame that fills the command buffer keeps its tail");
  check(g::frame_draw_stats().commands > 64,
        "and recorded more commands than one segment holds");
  check(!g::frame_draw_stats().any_error(), "without overrunning");

  g::begin_frame();
  fill(red);
  afterhours::begin_scissor_mode(0, 0, 64, 96);
  spend_the_buffer();
  fill(green);
  afterhours::end_scissor_mode();
  g::end_frame();
  check(is(pixel(32, 48), green),
        "inside the scissor, the draw after a flush lands");
  check(is(pixel(96, 48), red),
        "outside it, the flush did not drop the clip");

  const auto font_path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
                         "AtkinsonHyperlegible-Regular.ttf";
  const auto font = afterhours::load_font_from_file(font_path.c_str());
  g::begin_frame();
  fill(Color{0, 0, 0, 255});
  for (int i = 0; i < 40; i++)
    afterhours::draw_text_ex(font, "the quick brown fox",
                             Vector2Type{4, 4}, 16.f, 1.f,
                             Color{30, 30, 30, 255});
  afterhours::draw_text_ex(font, "TAIL", Vector2Type{40, 40}, 24.f, 1.f,
                           Color{255, 255, 255, 255});
  g::end_frame();
  int lit = 0;
  if (const auto frame =
          afterhours::capture_render_texture_rgba(g::get_render_texture()))
    for (int y = 36; y < 72; y++)
      for (int x = 32; x < 112; x++)
        lit += frame->pixels[(static_cast<std::size_t>(y) * frame->width + x) * 4] > 180;
  check(lit > 50, "text drawn after several flushes has its glyphs");
  check(g::frame_draw_stats().flushes >= 1, "and those flushes happened");

  g::begin_frame();
  fill(red);
  afterhours::flush_draw_batch();
  check(sgl_num_vertices() == 0, "flush_draw_batch frees the buffer");
  tail(green);
  check(!afterhours::check_draw_batch_limit(4), "a small batch is under");
  check(afterhours::check_draw_batch_limit(100000),
        "a batch that cannot fit flushes first");
  g::end_frame();
  check(is(pixel(64, 48), green),
        "what was drawn either side of an explicit flush is there");

  g::begin_frame();
  fill(red);
  sgl_push_matrix();
  sgl_translate(20.f, 10.f, 0.f);
  spend_the_buffer();
  afterhours::draw_rectangle({24, 24, 40, 28}, green);
  sgl_pop_matrix();
  g::end_frame();
  check(is(pixel(64, 48), green),
        "a translation survives the flushes inside it");

  auto child = afterhours::load_render_texture(24, 24);
  g::begin_frame();
  fill(red);
  afterhours::begin_texture_mode(child);
  afterhours::draw_rectangle({0, 0, 24, 24}, blue);
  afterhours::end_texture_mode();
  g::begin_frame();
  tail(green);
  g::end_frame();
  check(is(pixel(64, 48), green),
        "drawing again after a render texture lands");
  check(is(pixel(8, 8), red),
        "and what was there before it is still there");
  afterhours::unload_render_texture(child);

  g::begin_frame();
  sgl_begin_triangles();
  sgl_c4b(255, 255, 255, 255);
  for (int i = 0; i < 900; i++)
    sgl_v2f(static_cast<float>(i % 128), static_cast<float>(i % 96));
  sgl_end();
  g::end_frame();
  const auto overrun = g::frame_draw_stats();
  check(overrun.vertices_full && overrun.overran() && overrun.any_error(),
        "an overrun is in the stats");
  check(overrun.vertices == 512, "with what the buffer actually took");

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
