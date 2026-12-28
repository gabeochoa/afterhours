// Hanabi gap #640: a dashed border could not follow a rounded corner or
// state its pattern. Four straight runs restarted at each side over corners
// that were round everywhere else, and dash and gap were both twice the
// thickness.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/polyline.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {
std::vector<std::pair<double, double>> runs(double total,
                                            std::vector<float> pattern) {
  std::vector<std::pair<double, double>> out;
  polyline::for_each_pattern_run(total, pattern,
                                 [&](double a, double b) { out.emplace_back(a, b); });
  return out;
}
double ink(const std::vector<std::pair<double, double>> &rs) {
  double n = 0;
  for (auto [a, b] : rs) n += b - a;
  return n;
}
std::vector<std::array<Vector2Type, 4>> quads(RectangleType r, float roundness,
                                               float thickness,
                                               std::vector<float> pattern,
                                               std::bitset<4> corners =
                                                   std::bitset<4>().set()) {
  std::vector<std::array<Vector2Type, 4>> out;
  for_each_dashed_border_quad(r, roundness, 12, corners, thickness, pattern,
                              [&](const auto &q) { out.push_back(q); });
  return out;
}
double quad_area(const std::array<Vector2Type, 4> &q) {
  const auto tri = [](Vector2Type a, Vector2Type b, Vector2Type c) {
    return std::abs((static_cast<double>(b.x) - a.x) * (c.y - a.y) -
                    (static_cast<double>(b.y) - a.y) * (c.x - a.x)) * 0.5;
  };
  return tri(q[0], q[1], q[3]) + tri(q[3], q[1], q[2]);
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
Frame render(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(220), pixels(140)})
          .with_absolute_position(40, 40)
          .with_skip_grid_snap(true)
          .with_custom_background(Color{20, 20, 60, 255})
          .with_corner_radius(28)
          .with_rounded_corners(RoundedCorners().all_round())
          .with_border(Color{255, 255, 255, 255}, pixels(4),
                       BorderDashPattern{{16, 10}}));
  div(h.context(), mk(h.root(), 1),
      ComponentConfig{}
          .with_size({pixels(220), pixels(60)})
          .with_absolute_position(40, 220)
          .with_skip_grid_snap(true)
          .with_transparent_bg()
          .with_border_top(Color{255, 0, 0, 255}, pixels(4),
                           BorderDashPattern{{12, 8}}));
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  Frame f{capture_render_texture_rgba(graphics::get_render_texture())};
  CHECK(f.shot.has_value());
  return f;
}
} // namespace

TEST(patterns_a_thickness_cannot_state) {
  CHECK(runs(30, {3, 3}).size() == 5);
  CHECK(std::abs(ink(runs(30, {3, 3})) - 15) < 1e-9);
  auto dot = runs(64, {6, 3, 1, 3});
  CHECK(dot.size() == 10);
  CHECK(std::abs((dot[1].second - dot[1].first) - 1) < 1e-9);
  CHECK(std::abs(dot[1].first - 9) < 1e-9);
  CHECK(std::abs(ink(runs(40, {1, 3})) - 10) < 1e-9);
  CHECK(runs(24, {6}).size() == 2);          // odd: 6 on, 6 off
  CHECK(runs(24, {0, 0}).size() == 1);       // solid, not vanished
  CHECK(runs(24, {-3, 0}).size() == 1);
  CHECK(!runs(1000, {8, 5.6f}).empty());     // the ulp case terminates
  CHECK(BorderDashPattern({3, 3}).usable());
  CHECK(!BorderDashPattern({0, 3}).usable());
  CHECK(!BorderDashPattern({3, 0}).usable());
  CHECK(BorderDashPattern({1, 2, 3, 4, 5, 6, 7, 8, 9}).count == 8);
}

TEST(one_run_around_the_rounded_outline) {
  const RectangleType rect{10, 10, 200, 120};
  const auto qs = quads(rect, 56.f / 120.f, 4, {16, 10});
  CHECK(!qs.empty());
  // Phase zero is the top-left tangent, clockwise: x = 10 + 28, on the top.
  CHECK(std::abs(qs.front()[0].x - 38.f) < 0.5f);
  CHECK(std::abs(qs.front()[0].y - 10.f) < 0.5f);
  // Nothing outside the rect, which a centreline stroke cannot say.
  for (const auto &q : qs)
    for (Vector2Type p : q)
      CHECK(p.x >= 9.9f && p.x <= 210.1f && p.y >= 9.9f && p.y <= 130.1f);
  // A dash through a corner is adjoining quads sharing an edge, not a run
  // that restarted at the side.
  bool shared = false, in_corner = false;
  for (size_t i = 1; i < qs.size(); ++i)
    if (qs[i][0].x == qs[i - 1][3].x && qs[i][0].y == qs[i - 1][3].y)
      shared = true;
  for (const auto &q : qs)
    if (q[0].x > 185 && q[0].y > 12 && q[0].y < 36)
      in_corner = true;
  CHECK(shared);
  CHECK(in_corner);
  // Ink measured on the centreline: a 100x100 square at thickness 2 has a
  // 392px centreline, and 10/10 over it inks 200.
  double centreline = 0;
  for (const auto &q : quads({0, 0, 100, 100}, 0.f, 2, {10, 10})) {
    const Vector2Type a{(q[0].x + q[1].x) / 2, (q[0].y + q[1].y) / 2};
    const Vector2Type b{(q[3].x + q[2].x) / 2, (q[3].y + q[2].y) / 2};
    centreline += std::hypot(static_cast<double>(b.x) - a.x,
                             static_cast<double>(b.y) - a.y);
  }
  CHECK(std::abs(centreline - 200) < 0.01);
  // A pattern that inks everything is the solid ring, area and all.
  double dashed = 0;
  for (const auto &q : quads(rect, 56.f / 120.f, 4, {100000, 1}))
    dashed += quad_area(q);
  double solid = 0;
  const auto stations = border_stations(rect, 56.f / 120.f, 12,
                                        std::bitset<4>().set(), 4);
  for (size_t i = 0; i < stations.size(); ++i) {
    const auto &a = stations[i];
    const auto &b = stations[(i + 1) % stations.size()];
    solid += quad_area({a.outer, a.inner, b.inner, b.outer});
  }
  CHECK(std::abs(dashed - solid) < 0.01);
  // Square corners miter, and a thickness at the clamp emits no NaN.
  for (const auto &q : quads({0, 0, 60, 40}, 0.f, 40, {7, 5}))
    for (Vector2Type p : q)
      CHECK(std::isfinite(p.x) && std::isfinite(p.y));
}

TEST(classification) {
  Border mixed = Border::all(Color{255, 255, 255, 255}, pixels(2));
  mixed.top.style = BorderStyle::Dotted;
  CHECK(!mixed.is_uniform()); // used to take the solid ring path
  Border uniform = Border::all(Color{255, 255, 255, 255}, pixels(1),
                               BorderDashPattern{{3, 3}});
  CHECK(uniform.is_uniform());
  uniform.left.dash = BorderDashPattern{{6, 4}};
  CHECK(!uniform.is_uniform());
  // Dotted keeps its old lengths.
  BorderSide dotted{Color{255, 255, 255, 255}, pixels(3), BorderStyle::Dotted};
  const auto lengths = afterhours::ui::detail::border_dash_lengths(dotted);
  CHECK(lengths.size() == 2 && lengths[0] == 6.f && lengths[1] == 6.f);
}

TEST(dashed_rounded_card_pixels_both_renderers) {
  Frame imm = render(false);
  Frame bat = render(true);
  if (!imm.shot || !bat.shot) return;
  for (const Frame *f : {&imm, &bat}) {
    CHECK(f->pixel(42, 42).r < 60);   // the cut corner: no straight run
    CHECK(f->pixel(74, 41).r > 200);  // first dash, from the TL tangent
    CHECK(f->pixel(90, 41).r < 80);   // its gap
    CHECK(f->pixel(100, 41).r > 200); // and the next dash
    CHECK(f->pixel(150, 100).b > 40); // the card inside
    CHECK(f->pixel(46, 221).r > 200); // a lone dashed side, straight
    CHECK(f->pixel(58, 221).r < 60);
    CHECK(f->pixel(41, 221).r > 200); // corners included
  }
  // One geometry under both: the frames agree exactly.
  CHECK(imm.shot->pixels == bat.shot->pixels);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 360;
  config.height = 320;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("dashed border");
  graphics::shutdown();
  return result;
}
