// Raw-draw API (drawing_helpers.h): the raylib-shaped variants consumers
// kept calling raylib:: directly for. Runs on the none backend, which
// records draw calls, so what is pinned here is that each function records
// the right op with the right bounds; pixel behaviour is covered by
// sokol_raw_draw_test.

#include <cmath>
#include <cstdio>
#include <string>

#include "../src/drawing_helpers.h"
#include "../src/graphics.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static int count_op(const char *op) {
  int n = 0;
  for (const auto &c : capture::calls())
    if (c.op == op)
      n++;
  return n;
}

static const capture::DrawnCall *find_op(const char *op) {
  for (const auto &c : capture::calls())
    if (c.op == op)
      return &c;
  return nullptr;
}

static bool near(float a, float b) { return std::abs(a - b) < 0.01f; }

int main() {
  const Color white{255, 255, 255, 255};
  const Color red{255, 0, 0, 255};

  // Raylib draws need a GL context; headless gives one without a window.
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 200;
  cfg.height = 200;
  cfg.title = "raw draw test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  g::begin_drawing();
  capture::enable();

  // Rect variants record the rect they were given.
  capture::clear();
  draw_rectangle_rec(RectangleType{10, 20, 30, 40}, white);
  draw_rectangle_v(Vector2Type{1, 2}, Vector2Type{3, 4}, red);
  check(count_op("rectangle") == 2, "rec+v record rectangles");
  check(find_op("rectangle")->rect.x == 10.f, "rec keeps its rect");

  capture::clear();
  draw_rectangle_lines(RectangleType{5, 5, 50, 20}, white);
  draw_rectangle_lines_ex(RectangleType{5, 5, 50, 20}, 4.f, red);
  check(count_op("rectangle_outline") == 2, "lines+lines_ex record outlines");

  // Rotating a 40x10 rect 90 degrees about its top-left swaps the bounds.
  capture::clear();
  draw_rectangle_pro(RectangleType{100, 100, 40, 10}, Vector2Type{0, 0}, 90.f,
                     white);
  const auto *pro = find_op("rectangle_pro");
  check(pro != nullptr, "rectangle_pro records");
  check(pro && near(pro->rect.width, 10.f) && near(pro->rect.height, 40.f),
        "rectangle_pro bounds swap at 90 degrees");
  check(pro && near(pro->rect.x, 90.f) && near(pro->rect.y, 100.f),
        "rectangle_pro bounds rotate about the origin");

  // Zero rotation is the identity bounds.
  capture::clear();
  draw_rectangle_pro(RectangleType{10, 10, 40, 10}, Vector2Type{20, 5}, 0.f,
                     white);
  pro = find_op("rectangle_pro");
  check(pro && near(pro->rect.x, 10.f) && near(pro->rect.width, 40.f),
        "rectangle_pro at 0 degrees keeps bounds");

  capture::clear();
  draw_circle_lines_v(Vector2Type{50, 60}, 15.f, white);
  const auto *cl = find_op("circle_lines");
  check(cl && near(cl->rect.x, 35.f) && near(cl->rect.width, 30.f),
        "circle_lines_v bounds are centre minus radius");

  capture::clear();
  draw_ring_lines(100, 100, 10, 30, 0, 180, 16, white);
  const auto *rl = find_op("ring_lines");
  check(rl && near(rl->rect.x, 70.f) && near(rl->rect.width, 60.f),
        "ring_lines bounds use the outer radius");

  // Strip: one strip record plus one triangle per segment step.
  capture::clear();
  const Vector2Type strip[4] = {{0, 0}, {10, 0}, {10, 10}, {20, 10}};
  draw_triangle_strip(strip, 4, white);
  check(count_op("triangle_strip") == 1, "strip records once");
  check(count_op("triangle") == 2, "strip emits two triangles");
  const auto *ts = find_op("triangle_strip");
  check(ts && near(ts->rect.width, 20.f) && near(ts->rect.height, 10.f),
        "strip bounds cover all points");

  capture::clear();
  const Vector2Type fan[4] = {{50, 50}, {60, 50}, {60, 60}, {50, 60}};
  draw_triangle_fan(fan, 4, white);
  check(count_op("triangle_fan") == 1, "fan records once");
  check(count_op("triangle") == 2, "fan emits two triangles");

  // Degenerate input draws nothing.
  capture::clear();
  draw_triangle_strip(strip, 2, white);
  draw_triangle_fan(fan, 0, white);
  draw_spline_linear(strip, 1, 2.f, white);
  check(capture::calls().empty(), "degenerate point counts draw nothing");

  // Splines record one spline op plus sampled line segments.
  capture::clear();
  draw_spline_segment_bezier_quadratic(Vector2Type{0, 50}, Vector2Type{50, 0},
                                       Vector2Type{100, 50}, 3.f, white);
  check(count_op("spline") == 1, "quadratic spline records once");
  check(count_op("line") == 16, "quadratic spline samples 16 segments");
  check(count_op("circle") == 15, "thick spline discs fill the joints");
  const auto *sp = find_op("spline");
  check(sp && near(sp->rect.width, 100.f), "spline bounds span the endpoints");

  capture::clear();
  draw_spline_linear(strip, 4, 1.f, white);
  check(count_op("spline") == 1, "linear spline records once");
  check(count_op("line") == 3, "linear spline joins consecutive points");
  check(count_op("circle") == 0, "thin spline needs no joint discs");

  capture::clear();
  draw_spline_segment_bezier_cubic(Vector2Type{0, 0}, Vector2Type{20, 40},
                                   Vector2Type{80, 40}, Vector2Type{100, 0},
                                   2.f, white);
  draw_spline_segment_basis(Vector2Type{0, 0}, Vector2Type{20, 40},
                            Vector2Type{80, 40}, Vector2Type{100, 0}, 2.f,
                            red);
  draw_spline_segment_catmull_rom(Vector2Type{0, 0}, Vector2Type{20, 40},
                                  Vector2Type{80, 40}, Vector2Type{100, 0},
                                  2.f, white);
  check(count_op("spline") == 3, "cubic/basis/catmull each record a spline");

  // Text pro records as text with its content.
  capture::clear();
  draw_text_pro(Font{}, "tilted", Vector2Type{30, 40}, Vector2Type{0, 0},
                45.f, 20.f, 1.f, white);
  const auto *tp = find_op("text");
  check(tp && tp->text == std::string("tilted"), "text_pro records its text");

  // Scoped scissor constructs and destructs cleanly, nested included.
  {
    ScopedScissor outer(0, 0, 100, 100);
    ScopedScissor inner(10, 10, 50, 50);
    draw_rectangle_rec(RectangleType{20, 20, 5, 5}, white);
  }
  check(count_op("rectangle") >= 1, "draws inside nested scissors record");

  // Sprites, with a real uploaded texture. expect_drawn could see every
  // primitive the UI paints and none of the game, because draw_texture_pro
  // -- the funnel texture_manager sends sprites through -- recorded
  // nothing on either real backend.
  {
    const std::uint8_t pixels[4 * 2 * 4] = {};
    TextureType tex = load_texture_from_rgba(pixels, 4, 2);
    check(tex.id != 0, "fixture texture uploads");
    capture::clear();
    texture_manager::draw_texture_pro(
        tex, RectangleType{0, 0, 4, 2}, RectangleType{100, 80, 40, 20},
        Vector2Type{20, 10}, 0.f, white);
    draw_texture_rec(tex, RectangleType{0, 0, -4, 2}, Vector2Type{10, 150},
                     red);
    draw_texture(tex, 30, 150, white);
    draw_texture_ex(tex, Vector2Type{50, 150}, 0.f, 2.f, white);
    check(count_op("texture") == 4, "every sprite path records one texture");
    const auto *sprite = find_op("texture");
    check(sprite && near(sprite->rect.x, 80.f) && near(sprite->rect.y, 70.f) &&
              near(sprite->rect.width, 40.f),
          "a centred sprite records where it is, not its pivot");

    capture::clear();
    draw_texture_pro(tex, RectangleType{0, 0, 4, 2},
                     RectangleType{100, 100, 40, 10}, Vector2Type{20, 5},
                     90.f, white);
    sprite = find_op("texture");
    check(sprite && near(sprite->rect.x, 95.f) && near(sprite->rect.y, 80.f) &&
              near(sprite->rect.width, 10.f) && near(sprite->rect.height, 40.f),
          "a rotated sprite records rotated bounds");

    capture::clear();
    draw_texture_npatch(tex, RectangleType{20, 20, 80, 40}, 1, 1, 1, 1, white);
    const Vector2Type quad[4] = {{10, 100}, {60, 105}, {55, 140}, {5, 135}};
    draw_texture_quad(tex, quad, white);
    check(count_op("texture_npatch") == 1, "npatch records");
    check(count_op("texture_quad") == 1, "texture quad records once");
    check(count_op("texture") == 0, "neither also lands as a plain texture");

    auto rt = load_render_texture(32, 16);
    capture::clear();
    draw_render_texture(rt, 12, 24, white);
    const auto *rendered = find_op("render_texture");
    check(rendered && near(rendered->rect.x, 12.f) &&
              near(rendered->rect.width, 32.f),
          "a presented render texture records");
    unload_render_texture(rt);

    // A failed load paints nothing, so it must not satisfy expect_drawn,
    // and capture being off must not accumulate anything either.
    capture::clear();
    draw_texture_pro(TextureType{}, RectangleType{0, 0, 4, 2},
                     RectangleType{0, 0, 40, 20}, Vector2Type{}, 0.f, white);
    check(capture::calls().empty(), "an empty texture records nothing");
    capture::disable();
    draw_texture_pro(tex, RectangleType{0, 0, 4, 2},
                     RectangleType{0, 0, 40, 20}, Vector2Type{}, 33.f, white);
    check(capture::calls().empty(), "capture off records no sprite");
    capture::enable();
    unload_texture(tex);
  }

  g::end_drawing();
  g::shutdown();

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}
