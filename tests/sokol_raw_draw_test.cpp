// sokol_raw_draw_test.cpp
// Pixel proofs for the raw-draw variants (drawing_helpers.h): each block
// draws on headless Metal and asserts what the GPU produced, in the style
// of sokol_geometry_test. macOS/Metal only.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/drawing_helpers.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace g = afterhours::graphics;
using afterhours::Color;
using ::Vector2Type;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static constexpr int W = 200;
static constexpr int H = 200;
static const Color BLACK{0, 0, 0, 255};
static const Color WHITE{255, 255, 255, 255};

template <typename Draw> static std::vector<uint8_t> render(Draw draw) {
  g::begin_drawing();
  afterhours::draw_rectangle(RectangleType{0, 0, W, H}, BLACK);
  afterhours::draw_rectangle(RectangleType{0, 0, W, H}, BLACK);
  draw();
  g::end_drawing();
  auto shot = afterhours::capture_render_texture_rgba(
      g::metal_detail::g_headless_rt);
  if (!shot)
    return {};
  return shot->pixels;
}

static bool lit(const std::vector<uint8_t> &px, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * W + x) * 4;
  return px.size() == static_cast<size_t>(W) * H * 4 && px[i] > 127;
}

int main() {
  printf("=== sokol raw-draw tests ===\n\n");

  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "raw draw test";
  if (!g::init(cfg)) {
    printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }

  // draw_rectangle_rounded defaults to all corners: the corner pixel is
  // cut, the centre is filled. (The old empty-mask default drew square.)
  {
    auto px = render([] {
      afterhours::draw_rectangle_rounded(
          RectangleType{40, 40, 80, 60}, 1.0f, 8, WHITE);
    });
    check(!lit(px, 40, 40), "rounded default cuts the corner pixel");
    check(lit(px, 80, 70), "rounded default fills the centre");
  }

  // draw_rectangle_pro at 90 degrees: a 60x20 rect at (100,20) rotated
  // about its top-left covers x 80..100, y 20..80.
  {
    auto px = render([] {
      afterhours::draw_rectangle_pro(
          RectangleType{100, 20, 60, 20}, Vector2Type{0, 0},
          90.f, WHITE);
    });
    check(lit(px, 90, 50), "rect_pro fills the rotated body");
    check(!lit(px, 150, 30), "rect_pro leaves the unrotated area dark");
    check(!lit(px, 90, 10), "rect_pro stays below the pivot row");
  }

  // draw_circle_lines_v: ring pixels at radius, centre dark.
  {
    auto px = render([] {
      afterhours::draw_circle_lines_v(Vector2Type{100, 100}, 30.f, WHITE);
    });
    int rim = 0;
    for (int y = 95; y <= 105; y++)
      for (int x = 125; x <= 135; x++)
        if (lit(px, x, y)) rim++;
    printf("  circle rim band lit: %d\n", rim);
    check(rim > 0, "circle_lines_v paints the rim");
    check(!lit(px, 100, 100), "circle_lines_v leaves the centre dark");
  }

  // draw_ring_lines: outer rim painted, hole dark, cap painted.
  {
    auto px = render([] {
      afterhours::draw_ring_lines(100, 100, 10, 30, 0, 180, 24, WHITE);
    });
    int outer = 0, inner = 0;
    for (int y = 95; y <= 105; y++) {
      for (int x = 125; x <= 135; x++) if (lit(px, x, y)) outer++;
      for (int x = 105; x <= 115; x++) if (lit(px, x, y)) inner++;
    }
    printf("  ring outer band lit: %d, inner band lit: %d\n", outer, inner);
    check(outer > 0, "ring_lines paints the outer rim");
    check(inner > 0, "ring_lines paints the inner rim");
    check(!lit(px, 100, 100), "ring_lines leaves the hole dark");
    check(!lit(px, 100, 135), "ring_lines stops at the sweep end");
  }

  // Quadratic spline through (20,100) c(100,20) (180,100): the curve's
  // midpoint is (100,60).
  {
    auto px = render([] {
      afterhours::draw_spline_segment_bezier_quadratic(
          Vector2Type{20, 100}, Vector2Type{100, 20}, Vector2Type{180, 100},
          3.f, WHITE);
    });
    check(lit(px, 100, 60), "quadratic spline passes through its midpoint");
    check(lit(px, 20, 100), "quadratic spline starts at p1");
    check(!lit(px, 100, 100), "quadratic spline bows away from the chord");
  }

  // Triangle strip/fan rasterize.
  {
    auto px = render([] {
      const Vector2Type strip[4] = {{20, 20}, {60, 20}, {20, 60}, {60, 60}};
      afterhours::draw_triangle_strip(strip, 4, WHITE);
    });
    check(lit(px, 40, 40), "triangle strip fills its quad");
  }
  {
    auto px = render([] {
      const Vector2Type fan[4] = {{100, 100}, {140, 100}, {140, 140}, {100, 140}};
      afterhours::draw_triangle_fan(fan, 4, WHITE);
    });
    check(lit(px, 120, 120), "triangle fan fills its quad");
  }

  // Rotated text: 90 degrees sends the glyph run down the column below
  // the anchor instead of along the row.
  {
    const auto path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
                      "AtkinsonHyperlegible-Regular.ttf";
    const afterhours::Font font =
        afterhours::load_font_from_file(path.c_str());
    check(font.id != FONS_INVALID, "fixture font loads for text_pro");
    auto px = render([font] {
      afterhours::draw_text_pro(font, "IIIII",
                                Vector2Type{100, 40}, Vector2Type{0, 0}, 90.f,
                                20.f, 1.f, WHITE);
    });
    int below = 0, above = 0, right = 0, total = 0, minx = W, maxx = -1, miny = H, maxy = -1;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++)
        if (lit(px, x, y)) { total++; minx = std::min(minx, x); maxx = std::max(maxx, x); miny = std::min(miny, y); maxy = std::max(maxy, y); }
    printf("  text_pro total lit=%d bbox x %d..%d y %d..%d\n", total, minx, maxx, miny, maxy);
    for (int y = 55; y < 130; y++)
      for (int x = 75; x <= 105; x++) if (lit(px, x, y)) below++;
    for (int y = 0; y < 35; y++)
      for (int x = 95; x <= 105; x++) if (lit(px, x, y)) above++;
    for (int x = 130; x < 180; x++)
      for (int y = 40; y <= 55; y++) if (lit(px, x, y)) right++;
    printf("  text_pro lit below=%d above=%d right=%d\n", below, above, right);
    check(below > 0, "text_pro rotated run descends the column");
    check(right == 0, "text_pro leaves the unrotated row dark");
  }

  // A diamond is not its bounding box, textured or not (raylib emits
  // the four given vertices).
  {
    const Vector2Type diamond[4] = {{100, 20}, {180, 100}, {100, 180}, {20, 100}};
    auto px = render([&] { afterhours::draw_quad(diamond, WHITE); });
    check(lit(px, 100, 100), "quad fills the diamond centre");
    check(!lit(px, 25, 25), "quad leaves the bounding-box corner dark");
    const unsigned char halves[8] = {255, 0, 0, 255, 0, 0, 255, 255};
    TextureType tex = afterhours::load_texture_from_rgba(halves, 2, 1);
    px = render([&] { afterhours::draw_texture_quad(tex, diamond, WHITE); });
    check(lit(px, 100, 100) || px[(100 * W + 100) * 4 + 2] > 40,
          "texture quad fills the diamond centre");
    check(!lit(px, 25, 25), "texture quad leaves the bounding-box corner dark");
    const size_t left = (100 * W + 35) * 4, right = (100 * W + 165) * 4;
    check(px[left] > px[left + 2] + 80 && px[right + 2] > px[right] + 80,
          "texture quad keeps the corner UVs the right way round");
    afterhours::unload_texture(tex);
  }

  // 180 degrees is half a turn, not 180 radians: the run stays in a
  // shallow row to the left of the anchor.
  {
    const auto path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
                      "AtkinsonHyperlegible-Regular.ttf";
    const afterhours::Font font = afterhours::load_font_from_file(path.c_str());
    auto px = render([font] {
      afterhours::draw_text_pro(font, "IIIIIIIIII", Vector2Type{170, 110},
                                Vector2Type{0, 0}, 180.f, 20.f, 1.f, WHITE);
    });
    int total = 0, minx = W, maxx = -1, miny = H, maxy = -1;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++)
        if (lit(px, x, y)) { total++; minx = std::min(minx, x); maxx = std::max(maxx, x); miny = std::min(miny, y); maxy = std::max(maxy, y); }
    printf("  text_pro 180 bbox x %d..%d y %d..%d\n", minx, maxx, miny, maxy);
    check(total > 0 && maxy - miny <= 28, "text_pro 180 stays in one row");
    check(maxx <= 172, "text_pro 180 runs left of the anchor");
  }

  printf("%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed == checks_run)
    printf("All checks passed!\n");
  return checks_passed == checks_run ? 0 : 1;
}
