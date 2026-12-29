// Skew, perspective, clip insets and label skew, read back as pixels.
// Perspective is the one worth being careful about: rlgl applies its
// matrix on the CPU and drops w, so a panel through that path shears at
// full width and still looks like a tilt in a screenshot. The checks
// below compare ink against the projection arithmetic instead.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui_motion.h>

#include <cmath>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

Color pixel_at(const RGBACapture &cap, int x, int y) {
  const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(cap.width) +
                      static_cast<size_t>(x)) * 4;
  return Color{cap.pixels[off], cap.pixels[off + 1], cap.pixels[off + 2],
               cap.pixels[off + 3]};
}
bool near_color(Color a, Color b, int tol = 16) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol &&
         std::abs(a.b - b.b) <= tol;
}

RGBACapture render(ui_test::ImmTestHarness &h, bool batched) {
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
  auto cap = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(cap.has_value());
  return cap.value_or(RGBACapture{});
}

// The box round every pixel near `color`, or an empty rect.
RectangleType ink_bounds(const RGBACapture &cap, Color color,
                         RectangleType within = {0, 0, 800, 600}) {
  int x0 = 10000, y0 = 10000, x1 = -1, y1 = -1;
  for (int y = static_cast<int>(within.y);
       y < within.y + within.height && y < cap.height; ++y)
    for (int x = static_cast<int>(within.x);
         x < within.x + within.width && x < cap.width; ++x)
      if (near_color(pixel_at(cap, x, y), color, 40)) {
        x0 = std::min(x0, x);
        x1 = std::max(x1, x);
        y0 = std::min(y0, y);
        y1 = std::max(y1, y);
      }
  if (x1 < 0)
    return {};
  return {float(x0), float(y0), float(x1 - x0 + 1), float(y1 - y0 + 1)};
}

Entity &named(ui_test::ImmTestHarness &h, const char *name) {
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return *e;
  std::abort();
}

// The projection, written out here so the test isn't asking the library
// what it meant to do. Panel (100,100) 200x150, turned 60 degrees about
// its centre (200,175), eye 400px away.
Vector2Type project(float x, float y) {
  const float c = 0.5f, s = 0.8660254f, d = 400.f;
  const float u = x - 200.f, v = y - 175.f;
  const float w = 1.f + u * s / d;
  return {200.f + u * c / w, 175.f + v / w};
}

int ink_height_at(const RGBACapture &cap, int x, Color color) {
  int n = 0;
  for (int y = 0; y < cap.height; ++y)
    if (near_color(pixel_at(cap, x, y), color, 40))
      ++n;
  return n;
}

ComponentConfig panel_cfg() {
  return ComponentConfig{}
      .with_size({pixels(200), pixels(150)})
      .with_absolute_position(100, 100)
      .with_custom_background(Color{255, 0, 0, 255})
      .disable_rounded_corners()
      .with_debug_name("panel");
}

void check_perspective(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto p = div(h.context(), mk(h.root(), 0),
               panel_cfg().with_rotate_y(60.f).with_perspective(400.f));
  div(h.context(), mk(p.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(40), pixels(40)})
          .with_absolute_position(140, 55)
          .with_custom_background(Color{0, 255, 0, 255})
          .with_debug_name("child"));
  const auto cap = render(h, batched);
  const RectangleType ink = ink_bounds(cap, Color{255, 0, 0, 255});
  const Vector2Type tl = project(100, 100), tr = project(300, 100);
  const Vector2Type bl = project(100, 250);
  // Foreshortened, not sheared: dropping w would leave the panel spanning
  // the full arithmetic width of the CPU matrix, well past these edges.
  CHECK(std::fabs(ink.x - tl.x) < 3.f);
  CHECK(std::fabs(ink.x + ink.width - tr.x) < 3.f);
  CHECK(std::fabs(ink.y - tl.y) < 3.f);
  CHECK(std::fabs(ink.y + ink.height - bl.y) < 3.f);
  // Convergence is the part an orthographic tilt can't fake: the near
  // edge is taller than the far one by roughly the ratio of their w.
  const int near_h = ink_height_at(cap, static_cast<int>(tl.x) + 4,
                                   Color{255, 0, 0, 255});
  const int far_h = ink_height_at(cap, static_cast<int>(tr.x) - 4,
                                  Color{255, 0, 0, 255});
  CHECK(near_h > far_h * 1.3f);
  // The child rode along: its centre is where the projection puts it.
  const Vector2Type child = project(260, 175);
  CHECK(near_color(pixel_at(cap, static_cast<int>(child.x),
                            static_cast<int>(child.y)),
                   Color{0, 255, 0, 255}));
  // Bounds and hit-testing use the same projection.
  Entity &e = named(h, "panel");
  CHECK(std::fabs(transformed_bounds(e).x - tl.x) < 1.5f);
  CHECK(afterhours::ui::detail::point_in_hit_rect(e, e.get<UIComponent>(),
                                                  {child.x, child.y}));
  // Inside the bounding box, above the far edge's slope.
  CHECK(!afterhours::ui::detail::point_in_hit_rect(
      e, e.get<UIComponent>(), {tr.x - 4.f, tl.y + 4.f}));
}

void check_skew(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(200), pixels(100)})
          .with_absolute_position(100, 100)
          .with_skew_x(30.f).disable_rounded_corners()
          .with_custom_background(Color{255, 0, 0, 255})
          .with_label("lean")
          .with_font_size(pixels(28))
          .with_custom_text_color(Color{255, 255, 255, 255})
          .with_debug_name("panel"));
  const auto cap = render(h, batched);
  const RectangleType ink = ink_bounds(cap, Color{255, 0, 0, 255});
  // tan(30) * 100 of extra width, half each way from the centre.
  CHECK(std::fabs(ink.width - (200.f + 57.7f)) < 4.f);
  CHECK(std::fabs(ink.height - 100.f) < 3.f);
  CHECK(near_color(pixel_at(cap, 76, 105), Color{255, 0, 0, 255}));
  CHECK(near_color(pixel_at(cap, 324, 195), Color{255, 0, 0, 255}));
  Entity &e = named(h, "panel");
  CHECK(!afterhours::ui::detail::point_in_hit_rect(e, e.get<UIComponent>(),
                                                   {324.f, 105.f}));
  CHECK(afterhours::ui::detail::point_in_hit_rect(e, e.get<UIComponent>(),
                                                  {324.f, 195.f}));
}

void check_clip(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto p = div(h.context(), mk(h.root(), 0),
               panel_cfg().with_clip_inset(0.f, 0.f, 0.f, 80.f));
  div(h.context(), mk(p.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(60), pixels(60)})
          .with_absolute_position(0, 40)
          .with_custom_background(Color{0, 255, 0, 255})
          .with_debug_name("child"));
  const auto cap = render(h, batched);
  // The mask takes the children with it, which is the whole point of a
  // reveal: the green child is entirely in the clipped 80px.
  CHECK(ink_bounds(cap, Color{0, 255, 0, 255}).width == 0.f);
  const RectangleType ink = ink_bounds(cap, Color{255, 0, 0, 255});
  CHECK_APPROX(ink.x, 180.f);
  Entity &c = named(h, "child");
  CHECK(!afterhours::ui::detail::point_in_hit_rect(c, c.get<UIComponent>(),
                                                   {130.f, 170.f}));
  Entity &e = named(h, "panel");
  CHECK(afterhours::ui::detail::point_in_hit_rect(e, e.get<UIComponent>(),
                                                  {250.f, 170.f}));
}

void check_feather(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      panel_cfg().with_clip_inset(ClipInset{.feather = 60.f}));
  const auto cap = render(h, batched);
  // Feather measured inward: nothing at the edge, about half 30px in,
  // solid past 60. A scissor can only produce the first and last of these.
  const int edge = pixel_at(cap, 101, 175).r;
  const int half = pixel_at(cap, 130, 175).r;
  const int solid = pixel_at(cap, 200, 175).r;
  CHECK(edge < 30);
  CHECK(half > 80 && half < 180);
  CHECK(solid > 230);
  CHECK(pixel_at(cap, 90, 175).r == 0); // and nothing leaked outside
}

void check_label_skew(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(260), pixels(90)})
          .with_absolute_position(100, 100)
          .with_custom_background(Color{0, 0, 200, 255})
          .with_label("H")
          .with_font_size(pixels(72))
          .with_alignment(TextAlignment::Center)
          .with_custom_text_color(Color{255, 255, 255, 255})
          .with_label_skew(-25.f)
          .with_debug_name("word"));
  const auto cap = render(h, batched);
  // The box stays a box; only the glyphs lean.
  const RectangleType box = ink_bounds(cap, Color{0, 0, 200, 255});
  CHECK_APPROX(box.x, 100.f);
  CHECK_APPROX(box.width, 260.f);
  const RectangleType ink = ink_bounds(cap, Color{255, 255, 255, 255});
  CHECK(ink.height > 40.f);
  int top_x = 0, bottom_x = 0, top_n = 0, bottom_n = 0;
  for (int x = 0; x < 800; ++x) {
    if (near_color(pixel_at(cap, x, static_cast<int>(ink.y) + 4),
                   Color{255, 255, 255, 255}, 60)) {
      top_x += x;
      ++top_n;
    }
    if (near_color(
            pixel_at(cap, x, static_cast<int>(ink.y + ink.height) - 5),
            Color{255, 255, 255, 255}, 60)) {
      bottom_x += x;
      ++bottom_n;
    }
  }
  CHECK(top_n > 0 && bottom_n > 0);
  // Negative skew is the italic direction: the top sits to the right.
  CHECK(top_x / std::max(1, top_n) > bottom_x / std::max(1, bottom_n) + 10);
  TextEffects effects;
  effects.skew_x = -25.f;
  const RectangleType bounds =
      effects.transformed_bounds({100, 100, 260, 90});
  CHECK(bounds.width > 260.f + 30.f);
  CHECK(bounds.x < 100.f);
}

} // namespace

TEST(imm_perspective_converges) { check_perspective(false); }
TEST(batched_perspective_converges) { check_perspective(true); }
TEST(imm_skew_leans_the_subtree) { check_skew(false); }
TEST(batched_skew_leans_the_subtree) { check_skew(true); }
TEST(imm_clip_inset_takes_the_children) { check_clip(false); }
TEST(batched_clip_inset_takes_the_children) { check_clip(true); }
TEST(imm_clip_feather_fades_inward) { check_feather(false); }
TEST(batched_clip_feather_fades_inward) { check_feather(true); }
TEST(imm_label_skew_keeps_the_box) { check_label_skew(false); }
TEST(batched_label_skew_keeps_the_box) { check_label_skew(true); }

TEST(orthographic_tilt_does_not_converge) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0), panel_cfg().with_rotate_y(60.f));
  const auto cap = render(h, true);
  const RectangleType ink = ink_bounds(cap, Color{255, 0, 0, 255});
  CHECK(std::fabs(ink.width - 100.f) < 3.f); // 200 * cos(60)
  CHECK(std::fabs(ink.height - 150.f) < 3.f);
  const int left = ink_height_at(cap, static_cast<int>(ink.x) + 4,
                                 Color{255, 0, 0, 255});
  const int right = ink_height_at(cap, static_cast<int>(ink.x + ink.width) - 4,
                                  Color{255, 0, 0, 255});
  CHECK(std::abs(left - right) < 6);
}

TEST(clip_survives_a_flip) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      panel_cfg()
          .with_rotate_y(60.f)
          .with_perspective(400.f)
          .with_clip_inset(0.f, 100.f, 0.f, 0.f));
  const auto cap = render(h, true);
  const RectangleType ink = ink_bounds(cap, Color{255, 0, 0, 255});
  // The mask is in layout space, so the surviving half ends where the
  // projection puts the panel's centre line, not halfway across the ink.
  CHECK(std::fabs(ink.x + ink.width - 200.f) < 3.f);
  CHECK(std::fabs(ink.x - project(100, 100).x) < 3.f);
}

TEST(nested_clips_both_apply) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto p = div(h.context(), mk(h.root(), 0),
               panel_cfg().with_clip_inset(0.f, 0.f, 0.f, 40.f));
  div(h.context(), mk(p.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(200), pixels(150)})
          .with_absolute_position(0, 0)
          .with_custom_background(Color{0, 255, 0, 255})
          .with_clip_inset(50.f, 0.f, 0.f, 0.f));
  const auto cap = render(h, true);
  const RectangleType ink = ink_bounds(cap, Color{0, 255, 0, 255});
  CHECK_APPROX(ink.x, 140.f);
  CHECK_APPROX(ink.y, 150.f);
}

TEST(past_edge_on_still_hits) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      panel_cfg().with_rotate_y(180.f).with_perspective(400.f));
  h.layout_only();
  Entity &e = named(h, "panel");
  CHECK(afterhours::ui::detail::point_in_hit_rect(e, e.get<UIComponent>(),
                                                  {200.f, 175.f}));
  CHECK(!afterhours::ui::detail::point_in_hit_rect(e, e.get<UIComponent>(),
                                                   {50.f, 175.f}));
}

TEST(motion_flips_and_wipes) {
  ui_test::ImmTestHarness h;
  const auto build = [&] {
    h.begin_frame();
    ComponentConfig cfg = panel_cfg();
    cfg.with_perspective(600.f);
    cfg.with(ui_motion::on_appear(
        {.skew_x = {0.f, -8.f},
         .rotate_y = {0.f, 70.f},
         .clip_inset = {.left = {120.f, 0.f}, .feather = {40.f, 40.f}}},
        motion::ease(1.f, motion::linear())));
    div(h.context(), mk(h.root(), 0), cfg);
    h.layout_only();
  };
  build();
  named(h, "panel").get<motion::HasTracks>().advance(0.5f);
  build();
  const auto &mods = named(h, "panel").get<HasUIModifiers>();
  CHECK(std::fabs(mods.rotate_y - 35.f) < 1.f);
  CHECK(std::fabs(mods.skew_x + 4.f) < 0.2f);
  CHECK(mods.clip_inset.has_value());
  CHECK(std::fabs(mods.clip_inset->left - 60.f) < 2.f);
  CHECK(std::fabs(mods.clip_inset->feather - 40.f) < 1.f);
  CHECK(mods.perspective == 600.f);
}

TEST(reduced_motion_lands_a_flip) {
  motion::set_reduced(true);
  ui_test::ImmTestHarness h;
  h.begin_frame();
  ComponentConfig cfg = panel_cfg();
  cfg.with_perspective(600.f);
  cfg.with(ui_motion::on_appear({.rotate_y = {80.f, 0.f}},
                                motion::ease(1.f, motion::linear())));
  div(h.context(), mk(h.root(), 0), cfg);
  h.layout_only();
  motion::set_reduced(false);
  CHECK(named(h, "panel").get<HasUIModifiers>().rotate_y == 0.f);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("transform projection");
  graphics::shutdown();
  return result;
}
