// A headless run has text before any game font loads. Font{} is exactly
// what a dynamic raylib hands back for its default (the dlsym probe finds
// no LoadFontDefault in a dylib), and a texture-id-0 face is what raw
// LoadFontEx returns without a window; both must draw fallback text through
// afterhours, never reach raylib's zero-font substitution.
#define FMT_HEADER_ONLY
#include <fmt/format.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace afterhours;
static int run = 0, passed = 0;
static void check(bool c, const char *what) {
  run++;
  if (c) passed++; else fprintf(stderr, "  FAIL: %s\n", what);
}

static int ink(const RGBACapture &c, int y0, int y1) {
  int n = 0;
  for (int y = y0; y < y1; ++y)
    for (int x = 0; x < c.width; ++x) {
      const auto *p = &c.pixels[(static_cast<size_t>(y) * c.width + x) * 4];
      if (p[0] > 80 || p[1] > 80 || p[2] > 80) n++;
    }
  return n;
}

int main() {
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = 640;
  cfg.height = 300;
  if (!graphics::init(cfg)) return 1;

  check(ensure_default_font() == DefaultFontSource::Bundled,
        "headless default is the bundled face, loaded at init");
  check(font_is_usable(get_default_font()), "default has an atlas");

  const raylib::Font zero{}; // the dynamic-link default
  raylib::Font textureless = get_default_font();
  textureless.texture.id = 0; // the raw LoadFontEx result

  const auto m_zero = measure_text(zero, "Loading the bar", 28.f, 1.f);
  const auto m_real = measure_text(get_default_font(), "Loading the bar", 28.f, 1.f);
  check(m_zero.x == m_real.x && m_zero.x > 100.f,
        "a zero font measures as the face that will draw, not an estimate");
  check(measure_text(textureless, "Loading the bar", 28.f, 1.f).x == m_real.x,
        "an atlas-less font measures the same way");

  // The named safe load rebuilds an atlas in this same context.
  const raylib::Font safe = load_font_headless_safe(
      detail::bundled_default_font_path().c_str(), 32);
  check(font_is_usable(safe), "load_font_headless_safe returns an atlas");

  graphics::begin_frame();
  graphics::clear_background(Color{18, 22, 34, 255});
  draw_text_ex(zero, "Loading the bar", {40, 40}, 34.f, 1.f,
               Color{240, 235, 220, 255});
  draw_text_ex(textureless, "intro card, no font yet", {40, 110}, 24.f, 1.f,
               Color{150, 200, 255, 255});
  draw_text_ex(safe, "loaded headless-safe", {40, 180}, 24.f, 1.f,
               Color{170, 230, 170, 255});
  draw_text_ex(zero, "rotated fallback", {40, 250}, 20.f, 1.f,
               Color{255, 200, 150, 255}, -6.f, 40.f, 250.f);
  graphics::end_frame();
  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  check(shot.has_value(), "frame captures");
  if (shot) {
    printf("  ink rows: zero %d, textureless %d, safe %d, rotated %d\n",
           ink(*shot, 30, 95), ink(*shot, 100, 160), ink(*shot, 170, 225),
           ink(*shot, 225, 300));
    check(ink(*shot, 30, 95) > 300, "zero font drew fallback text");
    check(ink(*shot, 100, 160) > 200, "atlas-less font drew fallback text");
    check(ink(*shot, 170, 225) > 200, "headless-safe load drew");
    check(ink(*shot, 225, 300) > 100, "rotated fallback drew");
    if (const char *path = std::getenv("AH_GAPS2_SHOT")) {
      raylib::Image img{const_cast<unsigned char *>(shot->pixels.data()),
                        shot->width, shot->height, 1,
                        raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
      check(raylib::ExportImage(img, path), "screenshot written");
    }
  }
  graphics::shutdown();
  printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
