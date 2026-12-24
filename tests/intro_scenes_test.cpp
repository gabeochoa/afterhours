#define FMT_HEADER_ONLY
#include <fmt/format.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/intro_scenes.h>

#include <cstdio>
#include <cstdlib>

using namespace afterhours;
static int run = 0, passed = 0;
static void check(bool c, const char *e, int l) {
  run++;
  if (c) passed++; else fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check((e), #e, __LINE__)
static int ink(const RGBACapture &c) {
  int n = 0;
  for (size_t i = 0; i + 3 < c.pixels.size(); i += 4)
    if (c.pixels[i] > 70 || c.pixels[i + 1] > 90) n++;
  return n;
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 500;
  if (!graphics::init(config)) return 1;

  intro::Theme theme;
  theme.font = get_default_font();
  theme.viewport = [] { return Vector2Type{800, 500}; };
  theme.fade_in = 0.2f;
  theme.hold = 0.5f;
  theme.fade_out = 0.2f;

  auto logo_target = load_render_texture(128, 64);
  begin_texture_mode(logo_target);
  graphics::clear_background(Color{0, 0, 0, 0});
  draw_circle_v({64, 32}, 28, Color{90, 200, 140, 255});
  end_texture_mode();

  intro::Loading loading;
  IntroSequence seq;
  int finished = 0;
  seq.on_finished([&] { finished++; });
  seq.add(intro::logo_card(theme, "Pub Panic!", "a tiny bar"));
  seq.add(intro::texture_card(theme, texture_of(logo_target), {0, 0, 128, 64},
                              "studio"));
  seq.add(intro::engine_card(theme));
  seq.add(intro::loading_scene(theme, loading, "Pub Panic!"));

  auto frame = [&] {
    graphics::begin_frame();
    seq.draw();
    graphics::end_frame();
    return capture_render_texture_rgba(graphics::get_render_texture());
  };

  seq.update(0.2f); // logo held
  auto shot = frame();
  CHECK(shot && ink(*shot) > 800);
  seq.skip();
  seq.update(0.2f);
  shot = frame();
  CHECK(shot && ink(*shot) > 2000); // the texture card
  seq.skip();
  seq.update(0.2f);
  CHECK(frame().has_value());
  seq.skip();

  // Loading holds until the game says it is done, however long that is.
  loading.set(seq, 0.62f, "Loading furniture");
  seq.update(30.f);
  CHECK(!seq.finished() && seq.index() == 3);
  CHECK(seq.progress() == 0.62f);
  shot = frame();
  CHECK(shot && ink(*shot) > 1000);
  // The bar is lit to about 62% and dark after it.
  if (shot) {
    const int y = static_cast<int>(500 * 0.54f) + 9;
    auto green = [&](int x) {
      return shot->pixels[(static_cast<size_t>(y) * shot->width + x) * 4 + 1];
    };
    printf("  bar green early %d late %d\n", green(200), green(620));
    CHECK(green(200) > 150 && green(620) < 90);
    if (const char *path = std::getenv("AH_GAPS2_SHOT")) {
      raylib::Image img{const_cast<unsigned char *>(shot->pixels.data()),
                        shot->width, shot->height, 1,
                        raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
      CHECK(raylib::ExportImage(img, path));
    }
  }
  loading.set(seq, 1.f, "Ready");
  seq.update(2.f);
  CHECK(seq.finished() && finished == 1);

  // finish_all is the returning player.
  IntroSequence again;
  int done = 0;
  again.on_finished([&] { done++; });
  again.add(intro::logo_card(theme, "x"));
  again.add(intro::loading_scene(theme, loading));
  again.finish_all();
  CHECK(again.finished() && done == 1);
  again.finish_all();
  CHECK(done == 1);

  unload_render_texture(logo_target);
  graphics::shutdown();
  printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
