// A frame that overran sokol-gl lost everything drawn after the overrun, and
// nothing said so. One tall transcript label spent the whole vertex buffer
// and the window kept the early layers and lost both tab bars, both headers,
// both composer docks and the sibling pane, because they draw later. Every
// geometry assertion still passed, and which chrome survived was an accident
// of layer order.
//
// The buffers here are configured tiny, which is the other half of the
// change: a test should not have to draw a quarter of a million vertices to
// reach the edge, and neither should a consumer who wants a smaller buffer.
// Assertions are pixels for the tail of the frame and the stats for what it
// cost, because a still of a correct frame cannot show either.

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

// Far more than one segment holds, all of it somewhere the tail is not.
static void spend_the_buffer(int rectangles = 300) {
  for (int i = 0; i < rectangles; i++)
    afterhours::draw_rectangle(RectangleType{0, 0, 4, 4},
                               Color{40, 40, 90, 255});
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

  // The reported frame, at a size a test can hold: chrome drawn last, after
  // several buffers' worth of content.
  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 128, 96},
                             Color{255, 0, 0, 255});
  spend_the_buffer();
  afterhours::draw_rectangle(RectangleType{44, 34, 40, 28},
                             Color{0, 255, 0, 255});
  g::end_frame();
  const auto big = g::frame_draw_stats();
  std::fprintf(stderr,
               "        %llu vertices, %llu commands, %d segments, %d "
               "flushes, %d a segment\n",
               static_cast<unsigned long long>(big.vertices),
               static_cast<unsigned long long>(big.commands), big.segments,
               big.flushes, big.max_vertices);
  check(is(pixel(64, 48), Color{0, 255, 0, 255}),
        "the tail of a big frame is present");
  check(big.vertices > 512, "the frame drew more than one buffer holds");
  check(big.flushes >= 2, "it was flushed to make room, more than once");
  check(big.segments > big.flushes, "and the last segment ended the frame");
  check(!big.any_error(), "nothing overran");
  check(big.max_vertices == 512 && big.max_commands == 64,
        "the configured sizes are what the stats report");

  // Again, because the buffers a flush made are reused from the first after
  // a commit rather than grown every frame.
  g::begin_frame();
  spend_the_buffer();
  afterhours::draw_rectangle(RectangleType{44, 34, 40, 28},
                             Color{0, 0, 255, 255});
  g::end_frame();
  check(is(pixel(64, 48), Color{0, 0, 255, 255}),
        "the next big frame draws its tail too");
  check(!g::frame_draw_stats().any_error(), "still nothing overran");

  // A small frame is one segment and no flush, so the stats are the frame's
  // and not the last big one's.
  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 128, 96},
                             Color{10, 10, 10, 255});
  g::end_frame();
  const auto small = g::frame_draw_stats();
  check(small.vertices == 6 && small.segments == 1 && small.flushes == 0,
        "a small frame reports itself");

  // Commands fill before vertices when the state keeps changing.
  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 128, 96},
                             Color{255, 0, 0, 255});
  for (int i = 0; i < 200; i++) {
    afterhours::begin_scissor_mode(0, 0, 128, 96);
    afterhours::draw_rectangle(RectangleType{0, 0, 4, 4},
                               Color{40, 40, 90, 255});
  }
  afterhours::end_scissor_mode();
  afterhours::draw_rectangle(RectangleType{44, 34, 40, 28},
                             Color{0, 255, 0, 255});
  g::end_frame();
  check(is(pixel(64, 48), Color{0, 255, 0, 255}),
        "a frame that fills the command buffer keeps its tail");
  check(g::frame_draw_stats().commands > 64,
        "and recorded more commands than one segment holds");
  check(!g::frame_draw_stats().any_error(), "without overrunning");

  // The scissor a flushed segment applied is still the pass's scissor, so a
  // draw after the flush is clipped where the caller said.
  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 128, 96},
                             Color{255, 0, 0, 255});
  afterhours::begin_scissor_mode(0, 0, 64, 96);
  spend_the_buffer();
  afterhours::draw_rectangle(RectangleType{0, 0, 128, 96},
                             Color{0, 255, 0, 255});
  afterhours::end_scissor_mode();
  g::end_frame();
  check(is(pixel(32, 48), Color{0, 255, 0, 255}),
        "inside the scissor, the draw after a flush lands");
  check(is(pixel(96, 48), Color{255, 0, 0, 255}),
        "outside it, the flush did not drop the clip");

  // Text after a flush: glyph quads point into an atlas whose new glyphs are
  // still on the CPU until somebody uploads them, and end_drawing used to be
  // the only place that did.
  const auto font_path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
                         "AtkinsonHyperlegible-Regular.ttf";
  const auto font = afterhours::load_font_from_file(font_path.c_str());
  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 128, 96},
                             Color{0, 0, 0, 255});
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
        lit += frame->pixels[(static_cast<std::size_t>(y) * frame->width + x) *
                             4] > 180
                   ? 1
                   : 0;
  check(lit > 50, "text drawn after several flushes has its glyphs");
  check(g::frame_draw_stats().flushes >= 1, "and those flushes happened");

  // The explicit flush, which used to end a primitive and reopen it.
  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 128, 96},
                             Color{255, 0, 0, 255});
  afterhours::flush_draw_batch();
  check(sgl_num_vertices() == 0, "flush_draw_batch frees the buffer");
  afterhours::draw_rectangle(RectangleType{44, 34, 40, 28},
                             Color{0, 255, 0, 255});
  check(!afterhours::check_draw_batch_limit(4), "a small batch is under");
  check(afterhours::check_draw_batch_limit(100000),
        "a batch that cannot fit flushes first");
  g::end_frame();
  check(is(pixel(64, 48), Color{0, 255, 0, 255}),
        "what was drawn either side of an explicit flush is there");

  // Matrices are state, not buffer: a flush keeps them and records a fresh
  // uniform for the next segment.
  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 128, 96},
                             Color{255, 0, 0, 255});
  sgl_push_matrix();
  sgl_translate(20.f, 10.f, 0.f);
  spend_the_buffer();
  afterhours::draw_rectangle(RectangleType{24, 24, 40, 28},
                             Color{0, 255, 0, 255});
  sgl_pop_matrix();
  g::end_frame();
  check(is(pixel(64, 48), Color{0, 255, 0, 255}),
        "a translation survives the flushes inside it");

  // Switching to a render texture and back in one sokol-gfx frame. That used
  // to call sgl_draw() on the way out, which rewinds nothing, so the draws
  // after it were recorded behind the old commands in a buffer uploaded
  // once.
  auto child = afterhours::load_render_texture(24, 24);
  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 128, 96},
                             Color{255, 0, 0, 255});
  afterhours::begin_texture_mode(child);
  afterhours::draw_rectangle(RectangleType{0, 0, 24, 24},
                             Color{0, 0, 255, 255});
  afterhours::end_texture_mode();
  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{44, 34, 40, 28},
                             Color{0, 255, 0, 255});
  g::end_frame();
  check(is(pixel(64, 48), Color{0, 255, 0, 255}),
        "drawing again after a render texture lands");
  check(is(pixel(8, 8), Color{255, 0, 0, 255}),
        "and what was there before it is still there");
  afterhours::unload_render_texture(child);

  // One primitive bigger than a whole buffer still does not fit. What
  // changes is that the frame says so instead of presenting half a window.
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
