// Hanabi gap #633: a path that fills. The geometry is judged by area -- a
// fan across a notch has more of it than the shape does -- and then in pixels
// on raylib, including a widget whose path has to keep its parent's clip in
// both renderers, which is the part an on_draw_fg lambda could not do.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <cmath>
#include <limits>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

double shoelace(const std::vector<Vector2Type> &pts) {
  double a = 0;
  for (size_t i = 0; i < pts.size(); ++i) {
    const Vector2Type p = pts[i], q = pts[(i + 1) % pts.size()];
    a += static_cast<double>(p.x) * q.y - static_cast<double>(q.x) * p.y;
  }
  return std::abs(a) * 0.5;
}
double triangle_area(const std::vector<std::array<Vector2Type, 3>> &ts) {
  double a = 0;
  for (const auto &t : ts)
    a += std::abs((static_cast<double>(t[1].x) - t[0].x) * (t[2].y - t[0].y) -
                  (static_cast<double>(t[1].y) - t[0].y) * (t[2].x - t[0].x)) *
         0.5;
  return a;
}
void check_fills_exactly(const Path &path) {
  const FlatPath flat = flatten_path(path);
  CHECK(flat.subpaths.size() == 1);
  if (flat.subpaths.empty())
    return;
  const auto ts = triangulate_polygon(flat.subpaths[0].points);
  CHECK(!ts.empty());
  CHECK(std::abs(triangle_area(ts) - shoelace(flat.subpaths[0].points)) < 0.01);
}
double run_length(const std::vector<Vector2Type> &run) {
  double n = 0;
  for (size_t i = 0; i + 1 < run.size(); ++i)
    n += std::hypot(static_cast<double>(run[i + 1].x) - run[i].x,
                    static_cast<double>(run[i + 1].y) - run[i].y);
  return n;
}

// A card with a notch taken out of one side, and the tab foot the gap was
// filed about: a quadratic fillet whose interior is concave.
Path notched() {
  Path p;
  p.move_to(0, 0).line_to(100, 0).line_to(100, 35).line_to(55, 35)
      .line_to(55, 65).line_to(100, 65).line_to(100, 100).line_to(0, 100)
      .close();
  return p;
}
Path fillet(float r) {
  Path p;
  p.move_to(0, r).quad_to(0, 0, r, 0).line_to(r, r).close();
  return p;
}

struct Frame {
  std::optional<RGBACapture> shot;
  Color pixel(int x, int y) const {
    const size_t i =
        (static_cast<size_t>(y) * shot->width + static_cast<size_t>(x)) * 4;
    return Color{shot->pixels[i], shot->pixels[i + 1], shot->pixels[i + 2],
                 shot->pixels[i + 3]};
  }
};
Frame grab() {
  graphics::end_frame();
  Frame f{capture_render_texture_rgba(graphics::get_render_texture())};
  CHECK(f.shot.has_value());
  return f;
}
void begin() {
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
}
const Color kInk{255, 255, 255, 255};
} // namespace

TEST(concave_shapes_fill_their_own_area) {
  check_fills_exactly(notched());
  check_fills_exactly(fillet(12));
  check_fills_exactly(fillet(240));
  // A speech tail: a rounded-ish box whose bottom edge leaves and comes back.
  Path tail;
  tail.move_to(10, 0).line_to(110, 0).quad_to(120, 0, 120, 10)
      .line_to(120, 50).quad_to(120, 60, 110, 60).line_to(60, 60)
      .line_to(44, 84).line_to(40, 60).line_to(10, 60)
      .quad_to(0, 60, 0, 50).line_to(0, 10).quad_to(0, 0, 10, 0).close();
  check_fills_exactly(tail);
  // A ring with a gap cut in it: one outline, out along the outer arc and
  // back along the inner one. Simple, and no fan can fill it.
  Path ring;
  const float cx = 80, cy = 80;
  for (int i = 0; i <= 24; ++i) {
    const float a = 0.5f + (6.2831853f - 1.f) * i / 24.f;
    const Vector2Type p{cx + 60 * std::cos(a), cy + 60 * std::sin(a)};
    if (i == 0) ring.move_to(p); else ring.line_to(p);
  }
  for (int i = 24; i >= 0; --i) {
    const float a = 0.5f + (6.2831853f - 1.f) * i / 24.f;
    ring.line_to(cx + 34 * std::cos(a), cy + 34 * std::sin(a));
  }
  ring.close();
  check_fills_exactly(ring);
  // Either winding, and a shape with collinear and repeated points in it.
  Path backwards;
  backwards.move_to(0, 0).line_to(0, 50).line_to(50, 50).line_to(50, 25)
      .line_to(25, 25).line_to(25, 0).close();
  check_fills_exactly(backwards);
  Path messy;
  messy.move_to(0, 0).line_to(25, 0).line_to(50, 0).line_to(50, 0)
      .line_to(50, 50).line_to(0, 50).line_to(0, 0).close();
  check_fills_exactly(messy);
}

TEST(flattening_answers_to_a_tolerance_not_a_step_count) {
  const size_t small = flatten_path(fillet(12)).subpaths[0].points.size();
  const size_t big = flatten_path(fillet(480)).subpaths[0].points.size();
  CHECK(big > small * 2);
  const size_t coarse =
      flatten_path(fillet(480), 4.f).subpaths[0].points.size();
  CHECK(coarse < big);
  // Every point of the true quadratic is within the tolerance of the
  // polyline, which is the claim a step count cannot make.
  const auto pts = flatten_path(fillet(200), 0.25f).subpaths[0].points;
  double worst = 0;
  for (int i = 0; i <= 200; ++i) {
    const double t = i / 200.0;
    // (0,200) control (0,0) end (200,0)
    const double x = t * t * 200, y = (1 - t) * (1 - t) * 200;
    double best = 1e9;
    for (size_t j = 0; j + 1 < pts.size(); ++j) {
      const double ax = pts[j].x, ay = pts[j].y;
      const double dx = static_cast<double>(pts[j + 1].x) - ax;
      const double dy = static_cast<double>(pts[j + 1].y) - ay;
      const double len2 = dx * dx + dy * dy;
      const double f = len2 > 0 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / len2, 0.0, 1.0) : 0.0;
      best = std::min(best, std::hypot(x - (ax + dx * f), y - (ay + dy * f)));
    }
    worst = std::max(worst, best);
  }
  CHECK(worst <= 0.3);
  // Cubics, subpaths, a verb after close, and rubbish.
  Path p;
  p.move_to(0, 0).cubic_to(0, 60, 60, 60, 60, 0).close();
  p.line_to(20, 20).line_to(40, 20); // starts again at the closed start
  p.move_to(100, 100).line_to(140, 100);
  p.line_to(std::numeric_limits<float>::quiet_NaN(), 0).line_to(140, 140);
  const FlatPath flat = flatten_path(p);
  CHECK(flat.subpaths.size() == 3);
  CHECK(flat.subpaths[0].closed && flat.subpaths[0].points.size() > 6);
  CHECK(flat.subpaths[1].points.front().x == 0.f);
  CHECK(flat.subpaths[2].points.size() == 3); // the NaN verb, skipped
  CHECK(flatten_path(Path{}).empty());
  CHECK(triangulate_polygon({{0, 0}, {10, 0}}).empty());
  CHECK(triangulate_polygon({{0, 0}, {10, 0}, {20, 0}}).empty());
}

TEST(dash_patterns_carry_across_corners) {
  FlatSubpath corner{{{0, 0}, {30, 0}, {30, 30}}, false};
  // 20 on, 10 off over a 60px corner: the second dash starts exactly at the
  // corner and the first is one run, not one per segment.
  auto runs = path_stroke_runs(corner, DashPattern{{20, 10}});
  CHECK(runs.size() == 2);
  CHECK(std::abs(run_length(runs[0]) - 20) < 0.01);
  CHECK(std::abs(run_length(runs[1]) - 20) < 0.01);
  // A dash that straddles the corner stays one run with the corner inside it.
  runs = path_stroke_runs(corner, DashPattern{{40, 10}});
  CHECK(runs.size() == 2);
  CHECK(runs[0].size() == 3 && runs[0][1].x == 30.f && runs[0][1].y == 0.f);
  // Dash-dot, the pattern a single dash/gap pair cannot state.
  FlatSubpath line{{{0, 0}, {64, 0}}, false};
  runs = path_stroke_runs(line, DashPattern{{6, 3, 1, 3}});
  CHECK(runs.size() == 10);
  CHECK(std::abs(run_length(runs[0]) - 6) < 0.01);
  CHECK(std::abs(run_length(runs[1]) - 1) < 0.01);
  CHECK(std::abs(runs[1][0].x - 9) < 0.01);
  // Phase, closed outlines, an odd pattern, and the degenerate ones.
  runs = path_stroke_runs(line, DashPattern{{10, 10}, 5.f});
  CHECK(std::abs(run_length(runs[0]) - 5) < 0.01);
  FlatSubpath box{{{0, 0}, {10, 0}, {10, 10}, {0, 10}}, true};
  runs = path_stroke_runs(box, DashPattern{{5, 5}});
  double ink = 0;
  for (const auto &r : runs) ink += run_length(r);
  CHECK(std::abs(ink - 20) < 0.01); // the closing edge is walked too
  CHECK(DashPattern({6, 3, 1}).usable().size() == 6);
  CHECK(DashPattern({}).solid() && DashPattern({4, 0}).solid() &&
        DashPattern({0, 4}).solid() && DashPattern({-1, 4}).solid());
  CHECK(path_stroke_runs(line, DashPattern{{4, 0}}).size() == 1);
  CHECK(path_stroke_runs(box).size() == 1 &&
        path_stroke_runs(box)[0].size() == 5);
}

TEST(path_pixels) {
  begin();
  draw_path_filled(notched().transformed({20, 20}), kInk);
  draw_path_filled(fillet(80).transformed({180, 20}), kInk);
  Path dash;
  dash.move_to(20, 180).line_to(260, 180);
  draw_path_stroked(dash, 4, kInk, DashPattern{{16, 12}});
  Path curve;
  curve.move_to(20, 260).cubic_to(90, 190, 170, 300, 260, 230);
  draw_path_stroked(curve, 3, kInk);
  Frame f = grab();
  if (!f.shot) return;
  CHECK(f.pixel(40, 70).r > 200);   // the card
  CHECK(f.pixel(100, 70).r < 40);   // its notch, which a fan would paint
  CHECK(f.pixel(100, 30).r > 200 && f.pixel(100, 110).r > 200);
  CHECK(f.pixel(250, 90).r > 200);  // inside the fillet
  CHECK(f.pixel(186, 26).r < 40);   // the concave side of it
  CHECK(f.pixel(28, 180).r > 200 && f.pixel(42, 180).r < 40 &&
        f.pixel(56, 180).r > 200);
  CHECK(f.pixel(22, 259).r > 100);
}

namespace {
void widget_path(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto card = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size({pixels(120), pixels(120)})
                      .with_absolute_position(40, 40)
                      .with_skip_grid_snap(true)
                      .with_custom_background(Color{30, 30, 90, 255})
                      .with_overflow(Overflow::Hidden));
  // A path wider than its card: the clip is the renderer's, so the part
  // outside does not paint, in either renderer.
  Path wide;
  wide.move_to(0, 10).line_to(260, 10).line_to(260, 60).line_to(90, 60)
      .line_to(90, 40).line_to(0, 40).close();
  div(h.context(), mk(card.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(120), pixels(120)})
          .with_absolute_position(0, 0)
          .with_skip_grid_snap(true)
          .with_transparent_bg()
          .with_path_filled(wide, kInk)
          .with_path_stroked(Path{}.move_to(5, 100).line_to(115, 100), 4,
                             Color{255, 0, 0, 255}, DashPattern{{12, 8}}));
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  begin();
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  Frame f = grab();
  if (!f.shot) return;
  CHECK(f.pixel(70, 60).r > 200);        // the path, over the card's fill
  CHECK(f.pixel(200, 60).r < 40);        // clipped at the card's edge
  CHECK(f.pixel(70, 90).b > 60);         // the notch shows the card
  CHECK(f.pixel(50, 140).r > 200);       // a dash
  CHECK(f.pixel(61, 140).r < 120);       // and its gap
}
} // namespace

TEST(widget_path_immediate) { widget_path(false); }
TEST(widget_path_batched) { widget_path(true); }

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 480;
  config.height = 340;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("path");
  graphics::shutdown();
  return result;
}
