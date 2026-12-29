// Hanabi gap #631: one circular radius for every rounded corner. A tab flush
// against its card takes the card's 13 on the outside and its own 10 on the
// inside, and no radius makes a circle sit where a continuous corner sits.
//
// Capture cannot prove geometry -- a drawn call is an op, a rect and a colour
// -- so the outline is judged directly and the widgets in pixels.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <limits>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {
Vector2Type corner_point(const RoundedOutline &o, int corner, int step) {
  return o.points[static_cast<size_t>(corner * (o.steps + 1) + step)];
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
Frame scene(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  // The flush tab, with a border and a shadow, and a gradient card whose
  // corners are four different numbers.
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(220), pixels(90)})
          .with_absolute_position(40, 40)
          .with_skip_grid_snap(true)
          .with_custom_background(Color{220, 220, 220, 255})
          .with_corner_radii(CornerRadii{60, 12, 0, 0})
          .with_border(Color{255, 0, 0, 255}, pixels(4))
          .with_soft_shadow(0, 8, 16, Color{0, 80, 200, 160}));
  div(h.context(), mk(h.root(), 1),
      ComponentConfig{}
          .with_size({pixels(220), pixels(110)})
          .with_absolute_position(40, 180)
          .with_skip_grid_snap(true)
          .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255})
          .with_corner_radii(CornerRadii{40, 8, 40, 8})
          .with_corner_curve(CornerCurve::Continuous));
  div(h.context(), mk(h.root(), 2),
      ComponentConfig{}
          .with_size({pixels(120), pixels(60)})
          .with_absolute_position(320, 80)
          .with_skip_grid_snap(true)
          .with_custom_background(Color{0, 220, 180, 255})
          .with_corner_radii(CornerRadii{30, 6, 0, 0})
          .with_rotation(30.f));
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
  return grab();
}
} // namespace

TEST(each_radius_lands_on_its_own_corner) {
  const RectangleType rect{10, 20, 200, 120};
  // Outline order is top-right, bottom-right, bottom-left, top-left.
  const auto o = rounded_outline(rect, CornerShape{CornerRadii{40, 10, 0, 0}}, 8);
  CHECK(o.count == 36);
  CHECK_APPROX(corner_point(o, 0, 0).x, 200.f);  // TR tangent, 10 in
  CHECK_APPROX(corner_point(o, 0, 0).y, 20.f);
  CHECK_APPROX(corner_point(o, 1, 0).x, 210.f);  // square bottom-right
  CHECK_APPROX(corner_point(o, 1, 0).y, 140.f);
  CHECK_APPROX(corner_point(o, 3, 8).x, 50.f);   // TL tangent, 40 in
  CHECK_APPROX(corner_point(o, 3, 0).y, 60.f);
  // The mask: 3 TL, 2 TR, 1 BL, 0 BR.
  const CornerRadii masked = CornerRadii{1, 2, 3, 4}.masked(std::bitset<4>(0b1000));
  CHECK(masked.tl == 1 && masked.tr == 0 && masked.br == 0 && masked.bl == 0);
  CHECK((CornerRadii{1, 2, 3, 4}.masked(std::bitset<4>(0b0001)).br == 3));
  CHECK((CornerRadii{1, 2, 3, 4}.masked(std::bitset<4>(0b0010)).bl == 4));
  // A sharp corner stays sharp when a shadow grows the rect.
  CHECK(CornerRadii({13, 10, 0, 0}).offset(6).br == 0.f);
  CHECK(CornerRadii({13, 10, 0, 0}).offset(6).tl == 19.f);
}

TEST(clamping_keeps_the_ratio) {
  const auto a = clamp_corner_radii({0, 0, 100, 100}, {60, 60, 0, 0});
  CHECK_APPROX(a.tl, 50.f);
  CHECK_APPROX(a.tr, 50.f);
  const auto b = clamp_corner_radii({0, 0, 30, 100}, {30, 10, 0, 0});
  CHECK(std::abs(b.tl / b.tr - 3.f) < 0.001f);
  CHECK_APPROX(b.tl + b.tr, 30.f);
  const float nan = std::numeric_limits<float>::quiet_NaN();
  CHECK(!clamp_corner_radii({0, 0, 100, 100}, {nan, -5, 0, 0}).any());
  CHECK(!clamp_corner_radii({0, 0, 0, 100}, {10, 10, 10, 10}).any());
  CHECK(rounded_outline({0, 0, 100, 50}, CornerShape{CornerRadii::all(10)}, 0)
            .steps == 8);
  CHECK(rounded_outline({0, 0, 100, 50}, CornerShape{CornerRadii::all(10)}, 500)
            .steps == 64);
  // An inner outline pairs point for point even when a thickness eats a radius.
  const auto outer = rounded_outline({0, 0, 100, 60}, CornerShape{{30, 4, 0, 0}}, 8);
  const auto inner = ::afterhours::detail::inner_outline(
      {0, 0, 100, 60}, CornerShape{{30, 4, 0, 0}}, 8, 10.f);
  CHECK(outer.count == inner.count);
}

TEST(the_continuous_curve_hits_its_targets) {
  const RectangleType rect{0, 0, 300, 300};
  const auto cont = rounded_outline(
      rect, CornerShape{CornerRadii::all(80), CornerCurve::Continuous}, 16);
  const auto circ = rounded_outline(rect, CornerShape{CornerRadii::all(80)}, 16);
  CHECK(std::abs(cont.extension - 1.6f) < 0.001f);
  // It leaves the straight edge 60% earlier...
  CHECK_APPROX(corner_point(cont, 3, 16).x, 128.f);
  CHECK_APPROX(corner_point(circ, 3, 16).x, 80.f);
  // ...and still sits outside the circle at the diagonal: 0.260r against
  // 0.293r.
  const Vector2Type d = corner_point(cont, 3, 8);
  CHECK(std::abs(d.x - 80.f * 0.260f) < 0.5f);
  CHECK(std::abs(d.x - d.y) < 0.5f);
  CHECK(corner_point(circ, 3, 8).x > d.x + 2.f);
  for (size_t i = 0; i < cont.count; ++i)
    CHECK(cont.points[i].x >= -0.01f && cont.points[i].x <= 300.01f &&
          cont.points[i].y >= -0.01f && cont.points[i].y <= 300.01f);
  // A capsule has no budget, so it degrades into the circular one.
  const auto capsule = rounded_outline(
      {0, 0, 100, 20}, CornerShape{CornerRadii::all(10), CornerCurve::Continuous},
      8);
  CHECK(std::abs(capsule.extension - 1.f) < 0.001f);
  CHECK_APPROX(corner_point(capsule, 0, 8).y, corner_point(capsule, 1, 0).y);
  // One multiplier for the whole shape, tight side and all.
  const auto tight = rounded_outline(
      {0, 0, 100, 300},
      CornerShape{CornerRadii{40, 40, 10, 10}, CornerCurve::Continuous}, 8);
  CHECK(tight.extension > 1.f && tight.extension < 1.6f);
}

TEST(legacy_spellings_resolve_to_nothing) {
  HasRoundedCorners corners;
  corners.set(std::bitset<4>().set()).set_radius_px(13.f);
  CHECK(!resolve_corner_shape(corners, {0, 0, 200, 100}).has_value());
  corners.set_radius_px(std::nullopt).set_roundness(0.5f);
  CHECK(!resolve_corner_shape(corners, {0, 0, 200, 100}).has_value());
  corners.set_corner_curve(CornerCurve::Continuous);
  const auto shape = resolve_corner_shape(corners, {0, 0, 200, 100});
  CHECK(shape && std::abs(shape->radii.tl - 25.f) < 0.01f);
  // The three radius spellings clear each other, latest call wins.
  ComponentConfig config = ComponentConfig{}
                               .with_corner_radii({13, 10, 0, 0})
                               .with_corner_radius(8.f);
  CHECK(!config.corner_radii.has_value());
  config.with_corner_radii({13, 10, 0, 0});
  CHECK(!config.corner_radius.has_value() && !config.roundness.has_value());
  ComponentConfig merged = ComponentConfig{}
                               .with_corner_radii({13, 10, 0, 0})
                               .apply_overrides(
                                   ComponentConfig{}.with_roundness(0.5f));
  CHECK(!merged.corner_radii.has_value());
}

TEST(continuous_against_circular_in_pixels) {
  begin();
  draw_rectangle_corners({20, 20, 300, 300},
                         CornerShape{CornerRadii::all(80),
                                     CornerCurve::Continuous},
                         24, Color{255, 255, 255, 255});
  Frame cont = grab();
  begin();
  draw_rectangle_corners({20, 20, 300, 300}, CornerShape{CornerRadii::all(80)},
                         24, Color{255, 255, 255, 255});
  Frame circ = grab();
  if (!cont.shot || !circ.shot) return;
  // 22px in from the corner: inside the cubic (inset 20.8), outside the
  // circle (23.4). No radius fixes both at once, which is the gap.
  CHECK(cont.pixel(42, 42).r > 200);
  CHECK(circ.pixel(42, 42).r < 40);
  CHECK(cont.pixel(170, 21).r > 200 && circ.pixel(170, 21).r > 200);
  // And it bends earlier: at 100px along the top the continuous corner has
  // already left the edge where the circle is still on it.
  CHECK(circ.pixel(120, 21).r > 200);
}

TEST(a_flush_tab_a_gradient_and_a_rotation) {
  Frame imm = scene(false);
  Frame bat = scene(true);
  if (!imm.shot || !bat.shot) return;
  for (const Frame *f : {&imm, &bat}) {
    CHECK(f->pixel(44, 44).r < 120);       // the 60px corner is cut
    CHECK(f->pixel(252, 44).r > 150);      // the 12px one much less
    CHECK(f->pixel(42, 127).r > 150);      // square bottom, border and all
    CHECK(f->pixel(150, 85).r > 200);      // no hole in the middle
    CHECK(f->pixel(150, 136).b > 15);      // the shadow below it
    CHECK(f->pixel(50, 235).r > 150);      // gradient, red end
    CHECK(f->pixel(250, 235).b > 150);     // and blue
    CHECK(f->pixel(44, 184).r < 80);       // its 40px continuous corner
    CHECK(f->pixel(380, 110).g > 120);     // the rotated shape
  }
  CHECK(imm.shot->pixels == bat.shot->pixels);
}

TEST(a_legacy_widget_paints_the_legacy_call) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(220), pixels(110)})
          .with_absolute_position(40, 40)
          .with_skip_grid_snap(true)
          .with_custom_background(Color{200, 120, 60, 255})
          .with_corner_radius(18.f)
          .with_rounded_corners(RoundedCorners().all_round()));
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  begin();
  RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  Frame widget = grab();
  begin();
  draw_rectangle_rounded({40, 40, 220, 110}, 36.f / 110.f, 8,
                         Color{200, 120, 60, 255}, std::bitset<4>().set());
  Frame direct = grab();
  if (widget.shot && direct.shot)
    CHECK(widget.shot->pixels == direct.shot->pixels);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 520;
  config.height = 380;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("corner geometry");
  graphics::shutdown();
  return result;
}
