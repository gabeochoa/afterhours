// The paint features meeting each other, which is where a library that
// grew one clip at a time usually shows a seam: four radii on a clip and
// on glass, a polygon inside a rounded card, a polygon under a
// perspective tilt on one widget, a rotated clip inside the caller's
// own render target (windowed WM's mainRT), and a world panel whose
// rounded clip still clips at zoom. Both renderers where both exist.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
const Color BACKDROP{24, 30, 58, 255};
const Color TEAL{20, 150, 140, 255};
const Color BRASS{212, 160, 55, 255};

ComponentConfig at(float x, float y, float w, float h) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true);
}

std::optional<RGBACapture> render(ImmTestHarness &h, bool batched) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  return capture_render_texture_rgba(graphics::get_render_texture());
}

Color pixel(const RGBACapture &cap, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * cap.width + x) * 4;
  return Color{cap.pixels[i], cap.pixels[i + 1], cap.pixels[i + 2],
               cap.pixels[i + 3]};
}
bool near(Color a, Color b, int tol = 16) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol &&
         std::abs(a.b - b.b) <= tol;
}

void shaped_clip_and_glass(bool batched) {
  ImmTestHarness h;
  h.begin_frame();
  // TL and BR carry the radius; TR and BL are square. A single-radius
  // clip cuts all four or none, so the corners tell them apart.
  auto card =
      div(h.context(), mk(h.root(), 0),
          at(60, 50, 240, 170)
              .with_custom_background(Color{30, 34, 52, 255})
              .with_rounded_corners(std::bitset<4>().set())
              .with_corner_radii(CornerRadii{60.f, 0.f, 60.f, 0.f})
              .with_overflow(Overflow::Hidden));
  auto content = div(h.context(), mk(card.ent(), 0),
                     at(0, 0, 240, 170)
                         .with_custom_background(TEAL)
                         .disable_rounded_corners());
  // A polygon child inside the rounded target: its diagonal has to
  // survive nesting, and the card's corners still own the outside.
  auto poly = div(h.context(), mk(card.ent(), 1),
                  at(60, 40, 120, 90)
                      .with_custom_background(BRASS)
                      .disable_rounded_corners()
                      .with_clip_path({{0, 0}, {1, 0}, {0, 1}}));
  (void)poly;
  // Glass with the opposite radii and a strong tint over the backdrop.
  div(h.context(), mk(h.root(), 1),
      at(400, 50, 220, 170)
          .with_transparent_bg()
          .with_rounded_corners(std::bitset<4>().set())
          .with_corner_radii(CornerRadii{0.f, 60.f, 0.f, 60.f})
          .with_backdrop_blur(12.f, Color{220, 80, 60, 200}));
  h.layout_only();
  const auto &cmp = content.ent().get<UIComponent>();
  CHECK(!ui::detail::point_in_hit_rect(content.ent(), cmp, {66.f, 56.f}));
  CHECK(ui::detail::point_in_hit_rect(content.ent(), cmp, {294.f, 56.f}));
  auto cap = render(h, batched);
  CHECK(cap.has_value());
  if (!cap)
    return;
  CHECK(near(pixel(*cap, 66, 56), BACKDROP));   // TL cut
  CHECK(near(pixel(*cap, 294, 56), TEAL));      // TR square
  CHECK(near(pixel(*cap, 294, 214), BACKDROP)); // BR cut
  CHECK(near(pixel(*cap, 66, 214), TEAL));      // BL square
  CHECK(near(pixel(*cap, 135, 105), BRASS));    // polygon kept side
  CHECK(near(pixel(*cap, 225, 165), TEAL));     // polygon cut side
  // Glass tint follows its own radii, not one radius everywhere.
  CHECK(!near(pixel(*cap, 406, 56), BACKDROP, 30));  // TL square: tint
  CHECK(near(pixel(*cap, 614, 56), BACKDROP));       // TR cut
  CHECK(!near(pixel(*cap, 614, 214), BACKDROP, 30)); // BR square
  CHECK(near(pixel(*cap, 406, 214), BACKDROP));      // BL cut
}

void perspective_over_polygon(bool batched) {
  ImmTestHarness h;
  h.begin_frame();
  const RectangleType rect{200, 120, 300, 220};
  auto panel = div(h.context(), mk(h.root(), 0),
                   at(rect.x, rect.y, rect.width, rect.height)
                       .with_custom_background(TEAL)
                       .disable_rounded_corners()
                       .with_clip_path({{0, 0}, {1, 0}, {0, 1}})
                       .with_perspective(8.f, -30.f, 800.f));
  auto child = div(h.context(), mk(panel.ent(), 0),
                   at(0, 0, 300, 220)
                       .with_custom_background(BRASS)
                       .disable_rounded_corners());
  h.layout_only();
  const PerspectiveTransform tilt{8.f, -30.f, 800.f, 0.5f, 0.5f};
  const auto kept = perspective_project(rect, tilt, {260.f, 180.f});
  const auto cut = perspective_project(rect, tilt, {440.f, 300.f});
  CHECK(kept.has_value() && cut.has_value());
  const auto &cmp = child.ent().get<UIComponent>();
  CHECK(ui::detail::point_in_hit_rect(child.ent(), cmp, {kept->x, kept->y}));
  CHECK(!ui::detail::point_in_hit_rect(child.ent(), cmp, {cut->x, cut->y}));
  auto cap = render(h, batched);
  CHECK(cap.has_value());
  if (!cap)
    return;
  CHECK(near(pixel(*cap, static_cast<int>(kept->x),
                   static_cast<int>(kept->y)),
             BRASS, 24));
  CHECK(near(pixel(*cap, static_cast<int>(cut->x),
                   static_cast<int>(cut->y)),
             BACKDROP, 24));
}
} // namespace

TEST(four_radii_clip_glass_and_a_nested_polygon_imm) {
  shaped_clip_and_glass(false);
}
TEST(four_radii_clip_glass_and_a_nested_polygon_batched) {
  shaped_clip_and_glass(true);
}
TEST(perspective_tilts_a_polygon_on_one_widget_imm) {
  perspective_over_polygon(false);
}
TEST(perspective_tilts_a_polygon_on_one_widget_batched) {
  perspective_over_polygon(true);
}

TEST(a_rotated_clip_nests_in_the_callers_target) {
  // Windowed WM draws its UI into mainRT. The rotated detour used to
  // refuse a caller target and keep the axis-aligned scissor; nested
  // texture mode means it doesn't have to.
  ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.begin_frame();
  auto card = div(h.context(), mk(h.root(), 0),
                  at(200, 170, 360, 220)
                      .with_custom_background(Color{38, 44, 72, 255})
                      .with_corner_radius(36)
                      .with_overflow(Overflow::Hidden)
                      .with_rotation(24.f)
                      .with_rotated_clip());
  div(h.context(), mk(card.ent(), 0),
      at(-100, -70, 560, 360)
          .with_custom_background(BRASS)
          .disable_rounded_corners());
  h.layout_only();
  auto rt = load_render_texture(800, 600);
  begin_texture_mode(rt);
  graphics::clear_background(BACKDROP);
  RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  end_texture_mode();
  auto cap = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  CHECK(cap.has_value());
  if (!cap)
    return;
  // Inside the turned card at its centre; a point the axis-aligned
  // box covers but the turned shape doesn't stays backdrop.
  CHECK(near(pixel(*cap, 380, 280), BRASS, 24));
  const float rad = 24.f * 3.14159265f / 180.f;
  const auto turned = [&](float x, float y) {
    const float dx = x - 380.f, dy = y - 280.f;
    return Vector2Type{380.f + dx * std::cos(rad) - dy * std::sin(rad),
                       280.f + dx * std::sin(rad) + dy * std::cos(rad)};
  };
  const Vector2Type just_inside = turned(210.f, 280.f);
  const Vector2Type cut_corner = turned(206.f, 176.f);
  CHECK(near(pixel(*cap, static_cast<int>(just_inside.x),
                   static_cast<int>(just_inside.y)),
             BRASS, 24));
  CHECK(near(pixel(*cap, static_cast<int>(cut_corner.x),
                   static_cast<int>(cut_corner.y)),
             BACKDROP, 24));
}

TEST(a_world_panel_keeps_its_rounded_clip) {
  ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.begin_frame();
  const WorldCamera camera{{400.f, 300.f}, {330.f, 260.f}, 1.6f};
  auto panel = div(h.context(), mk(h.root(), 0),
                   at(220, 180, 220, 160)
                       .with_world_anchor(camera, 5.f)
                       .with_custom_background(Color{38, 92, 110, 255})
                       .with_rounded_corners(std::bitset<4>().set())
                       .with_corner_radii(CornerRadii{50.f, 0.f, 50.f, 0.f})
                       .with_overflow(Overflow::Hidden));
  div(h.context(), mk(panel.ent(), 0),
      at(0, 0, 220, 160)
          .with_custom_background(BRASS)
          .disable_rounded_corners());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  WorldQueue<ui_test::TestInputAction> queue(camera);
  queue.panel(panel.ent().id);
  queue.flush(h.context(), fonts);
  graphics::end_frame();
  auto cap = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(cap.has_value());
  if (!cap)
    return;
  const auto at_world = [&](float x, float y) {
    const Vector2Type s = camera.world_to_screen({x, y});
    return pixel(*cap, static_cast<int>(std::round(s.x)),
                 static_cast<int>(std::round(s.y)));
  };
  CHECK(near(at_world(330.f, 260.f), BRASS, 24));    // centre
  CHECK(near(at_world(226.f, 186.f), BACKDROP, 24)); // rounded TL
  CHECK(near(at_world(434.f, 186.f), BRASS, 24));    // square TR
}

TEST(the_gaussian_mask_knows_four_radii) {
  shadow_raster::MaskSpec spec{200, 140, 0, 0b1111, 4.f, 0.f, 1.f};
  spec.corner_shape = CornerShape{CornerRadii{60.f, 0.f, 60.f, 0.f},
                                  CornerCurve::Circular};
  const auto mask = shadow_raster::rasterise_mask(spec);
  CHECK(mask.has_value());
  if (!mask)
    return;
  const auto alpha = [&](int x, int y) {
    return static_cast<int>(
        mask->alpha[static_cast<size_t>(y + mask->pad) * mask->width + x +
                    mask->pad]);
  };
  CHECK(alpha(4, 4) < 30);       // rounded away
  CHECK(alpha(190, 10) > 200);    // square corner keeps its shadow
  CHECK(alpha(196, 136) < 30);
  CHECK(alpha(10, 130) > 200);
  spec.corner_shape->curve = CornerCurve::Continuous;
  const auto continuous = shadow_raster::rasterise_mask(spec);
  CHECK(continuous.has_value());
  CHECK(continuous->alpha != mask->alpha);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("paint composition");
  graphics::shutdown();
  return result;
}
