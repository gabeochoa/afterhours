// graphics::prewarm (hanabi #155): one offscreen frame through the real
// pipelines, presented to nobody and counted as no frame.
//
// --cold and --prewarmed are the measurement, one process each, because a
// pipeline is only cold once: both load a font, then time the first frame of
// the same scene, and the prewarmed one times the prewarm separately so the
// cost is attributed rather than hidden.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include <ctime>
#include <cstdio>
#include <cstring>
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

static bool init_headless() {
  g::Config config;
  config.display = g::DisplayMode::Headless;
  config.width = 320;
  config.height = 240;
  config.title = "prewarm";
  return g::init(config);
}

static afterhours::Font load_fixture() {
  return afterhours::load_font_from_file(
      AFTERHOURS_TEST_FIXTURES "/AtkinsonHyperlegible-Regular.ttf");
}

// A first frame's worth of app: panels, text at two sizes, a texture, blends.
static void scene(afterhours::Font font, TextureType texture) {
  afterhours::draw_rectangle(RectangleType{0, 0, 320, 240},
                             Color{24, 28, 38, 255});
  for (int i = 0; i < 24; ++i) {
    const float y = 8.f + static_cast<float>(i) * 10.f;
    afterhours::draw_rectangle_rounded(RectangleType{8, y, 200, 8}, 0.4f, 8,
                                       Color{45, 110, 230, 255});
    afterhours::draw_text_ex(font, "The quick brown fox 0123456789",
                             Vector2Type{12, y}, 14.f, 1.f,
                             Color{255, 255, 255, 255});
  }
  afterhours::draw_text_ex(font, "Heading", Vector2Type{220, 8}, 28.f, 1.f,
                           Color{255, 255, 255, 255});
  afterhours::draw_texture_pro(texture, RectangleType{0, 0, 8, 8},
                               RectangleType{224, 64, 80, 80},
                               Vector2Type{0, 0}, 0.f,
                               Color{255, 255, 255, 255}, -1);
  afterhours::set_blend_mode(afterhours::blend::Mode::Additive);
  afterhours::draw_circle_v(Vector2Type{264, 180}, 32.f, Color{90, 60, 20, 255});
  afterhours::set_blend_mode(afterhours::blend::Mode::Alpha);
}

// CPU time, not wall: these boxes are shared, and compilation is CPU work
// while a commit is not a wait.
static double cpu_now() {
  return static_cast<double>(std::clock()) / CLOCKS_PER_SEC * 1000.0;
}
static double milliseconds(double from) { return cpu_now() - from; }

static int measure(bool warm) {
  if (!init_headless())
    return 1;
  const afterhours::Font font = load_fixture();
  std::uint8_t pixels[8 * 8 * 4]{};
  for (auto &p : pixels)
    p = 200;
  TextureType texture = afterhours::load_texture_from_rgba(pixels, 8, 8);
  double prewarm_ms = 0.0;
  if (warm) {
    const double from = cpu_now();
#ifdef AFTER_HOURS_SOKOL
    // The app's half, and the documented order: rasterise its glyphs first so
    // the atlas upload rides the prewarm commit.
    afterhours::prewarm_text(font, "The quick brown fox 0123456789", 14.f);
    afterhours::prewarm_text(font, "Heading", 28.f);
#endif
    if (!g::prewarm())
      return 1;
    prewarm_ms = milliseconds(from);
  }
  double first = 0.0, steady = 0.0;
  for (int i = 0; i < 11; ++i) {
    const double from = cpu_now();
    g::begin_frame();
    const double began = milliseconds(from);
    scene(font, texture);
    const double drew = milliseconds(from);
    g::end_frame();
    const double took = milliseconds(from);
    if (i == 0) std::printf("  begin=%.3f scene=%.3f end=%.3f\n", began, drew-began, took-drew);
    if (i == 0)
      first = took;
    else
      steady += took / 10.0;
  }
  std::printf("%s prewarm=%.3fms first=%.3fms steady=%.3fms\n",
              warm ? "prewarmed" : "cold", prewarm_ms, first, steady);
  return 0;
}

int main(int argc, char **argv) {
  if (argc == 2 && std::strcmp(argv[1], "--cold") == 0)
    return measure(false);
  if (argc == 2 && std::strcmp(argv[1], "--prewarmed") == 0)
    return measure(true);

  check(!g::prewarm(), "no GPU yet, nothing warmed");
  if (!init_headless()) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
#ifdef AFTER_HOURS_SOKOL
  sg_enable_stats();
  const double simulated = g::get_time();
#endif
  afterhours::capture::clear();
  afterhours::capture::enable();
  check(g::prewarm(), "prewarm runs after init with no font loaded");
  check(afterhours::capture::calls().empty(),
        "and records nothing the app drew");
  check(g::get_frame_count() == 0, "and is not a frame");
#ifdef AFTER_HOURS_SOKOL
  const auto stats = sg_query_stats().prev_frame;
  std::printf("prewarm submitted %u passes, %u draws\n", stats.num_passes,
              stats.num_draw);
  check(stats.num_passes == 1 && stats.num_draw >= 4,
        "but real draws were submitted, not merely recorded");
  check(g::get_time() == simulated, "simulated time does not move");
#endif

  const afterhours::Font font = load_fixture();
  check(g::prewarm(), "a font loaded later gets its text path on a second call");

  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 320, 240}, Color{255, 0, 0, 255});
  g::end_frame();
  check(!afterhours::capture::calls().empty(), "the app's own draw records");
  const int frames = g::get_frame_count();
  const std::size_t recorded = afterhours::capture::calls().size();

  afterhours::set_blend_mode(afterhours::blend::Mode::Additive);
  const std::size_t transitions = afterhours::blend::detail::transition_count();
  check(g::prewarm(), "prewarm between frames");
  check(afterhours::blend::current() == afterhours::blend::Mode::Additive,
        "the caller's blend mode is restored");
  check(afterhours::blend::detail::transition_count() == transitions,
        "and the transition count is the app's, not this call's");
  afterhours::set_blend_mode(afterhours::blend::Mode::Alpha);
  check(g::get_frame_count() == frames &&
            afterhours::capture::calls().size() == recorded,
        "frame count and capture are as they were");
  const auto shot = afterhours::capture_render_texture_rgba(g::get_render_texture());
  check(shot.has_value() && shot->pixels.size() >= 4 && shot->pixels[0] > 250 &&
            shot->pixels[1] < 5,
        "the headless target was not the scratch");
  afterhours::capture::disable();

#ifdef AFTER_HOURS_SOKOL
  g::begin_frame();
  check(!g::prewarm(), "an open pass refuses");
  g::end_frame();
  auto child = afterhours::load_render_texture(16, 16);
  afterhours::begin_texture_mode(child);
  afterhours::end_texture_mode();
  check(!g::prewarm(), "uncommitted work refuses");
  g::end_drawing();
  afterhours::unload_render_texture(child);
#endif

  std::uint8_t pixels[8 * 8 * 4]{};
  for (auto &p : pixels)
    p = 200;
  TextureType texture = afterhours::load_texture_from_rgba(pixels, 8, 8);
  g::begin_frame();
  scene(font, texture);
  g::end_frame();
  check(afterhours::capture_render_texture_rgba(g::get_render_texture())
            .has_value(),
        "a real frame still draws and reads back");
  afterhours::unload_texture(texture);

  g::shutdown();
  check(!g::prewarm(), "and not after shutdown");
  std::printf("graphics_prewarm_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures ? 1 : 0;
}
