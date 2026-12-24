// A scaled parent used to move a child's box and leave everything inside
// the box at 1x: glyphs, border thickness, custom draws. These drive the
// real renderers and read pixels, because the rect was never the part
// that was wrong.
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

// Parent at (50,50), 2x about its top-left, so layout (x,y) lands at
// (50 + 2(x-50), 50 + 2(y-50)) and every expected pixel below is that
// arithmetic rather than anything the library told us.
void build_scaled(ui_test::ImmTestHarness &h) {
  h.begin_frame();
  auto parent = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(160), pixels(90)})
                        .with_absolute_position(50, 50)
                        .with_scale(2.f)
                        .with_origin(0.f, 0.f)
                        .with_custom_background(Color{30, 30, 60, 255})
                        .with_debug_name("parent"));
  div(h.context(), mk(parent.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(60), pixels(30)})
          .with_absolute_position(10, 10)
          .with_custom_background(Color{255, 0, 0, 255})
          .with_on_draw_fg([](RenderPrimitive::DrawContext d) {
            // 10x10 in layout space. The callback knows nothing about the
            // panel's scale, and shouldn't have to.
            draw_rectangle({d.rect.x, d.rect.y, 10.f, 10.f},
                           Color{0, 255, 0, 255});
          })
          .with_debug_name("child"));
  div(h.context(), mk(parent.ent(), 1),
      ComponentConfig{}
          .with_size({pixels(60), pixels(30)})
          .with_absolute_position(90, 10)
          .with_background(Theme::Usage::None)
          .with_border_top(Color{0, 0, 255, 255}, pixels(4.f))
          .with_on_draw_over([](RectangleType r) {
            draw_rectangle({r.x, r.y + 20.f, 10.f, 10.f},
                           Color{255, 255, 0, 255});
          })
          .with_debug_name("bordered"));
}

void check_scaled_pixels(bool batched) {
  ui_test::ImmTestHarness h;
  build_scaled(h);
  const auto cap = render(h, batched);
  // Child layout (60,60)-(120,90) -> screen (70,70)-(190,130).
    CHECK(near_color(pixel_at(cap, 180, 115), Color{255, 0, 0, 255}));
  CHECK(!near_color(pixel_at(cap, 65, 100), Color{255, 0, 0, 255}));
  // The custom 10px square paints 20px: (70,70)-(90,90). Before the
  // matrix it painted 10, in a box that had already doubled.
  CHECK(near_color(pixel_at(cap, 87, 87), Color{0, 255, 0, 255}));
  CHECK(near_color(pixel_at(cap, 93, 87), Color{255, 0, 0, 255}));
  // A 4px top border at layout y=60 is 8px of blue from y=70.
  CHECK(near_color(pixel_at(cap, 260, 76), Color{0, 0, 255, 255}));
  CHECK(!near_color(pixel_at(cap, 260, 82), Color{0, 0, 255, 255}));
  // Over-paint: layout (140,80) 10x10 -> screen (230,110) 20x20.
  CHECK(near_color(pixel_at(cap, 247, 127), Color{255, 255, 0, 255}));
}

void check_glyphs_scale(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  const auto label_cfg = [](const char *name) {
    return ComponentConfig{}
        .with_size({pixels(120), pixels(40)})
        .with_label("H")
        .with_font_size(pixels(24))
        .with_custom_text_color(Color{255, 255, 255, 255})
        .with_background(Theme::Usage::None)
        .with_debug_name(name);
  };
  auto parent = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(140), pixels(60)})
                        .with_absolute_position(40, 40)
                        .with_scale(2.f)
                        .with_origin(0.f, 0.f)
                        .with_background(Theme::Usage::None));
  div(h.context(), mk(parent.ent(), 0),
      label_cfg("scaled").with_absolute_position(0, 0));
  div(h.context(), mk(h.root(), 1),
      label_cfg("plain").with_absolute_position(500, 400));
  const auto cap = render(h, batched);
  const RectangleType scaled = ink_bounds(cap, Color{255, 255, 255, 255},
                                          {0, 0, 400, 300});
  const RectangleType plain = ink_bounds(cap, Color{255, 255, 255, 255},
                                         {400, 300, 400, 300});
  CHECK(plain.height > 8.f);
  // An explicit font size is the case that broke: auto-fit text grew with
  // its box by accident, a sized label didn't grow at all.
  CHECK(scaled.height > plain.height * 1.7f);
  CHECK(scaled.height < plain.height * 2.4f);
  CHECK(scaled.width > plain.width * 1.7f);
}

void check_non_uniform(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(100), pixels(100)})
          .with_absolute_position(100, 100)
          .with_scale_xy(2.f, 0.5f)
          .with_origin(0.f, 0.f)
          .with_custom_background(Color{255, 0, 0, 255})
          .with_debug_name("squash"));
  const auto cap = render(h, batched);
  const RectangleType ink = ink_bounds(cap, Color{255, 0, 0, 255});
  CHECK_APPROX(ink.x, 100.f);
  CHECK_APPROX(ink.width, 200.f);
  CHECK_APPROX(ink.height, 50.f);
  Entity &e = named(h, "squash");
  const RectangleType bounds = transformed_bounds(e);
  CHECK_APPROX(bounds.width, 200.f);
  CHECK_APPROX(bounds.height, 50.f);
  CHECK(afterhours::ui::detail::point_in_hit_rect(e, e.get<UIComponent>(), {290.f, 140.f}));
  // Inside the layout box, outside what painted.
  CHECK(!afterhours::ui::detail::point_in_hit_rect(e, e.get<UIComponent>(), {150.f, 190.f}));
}

} // namespace

TEST(imm_scaled_subtree_pixels) { check_scaled_pixels(false); }
TEST(batched_scaled_subtree_pixels) { check_scaled_pixels(true); }
TEST(imm_glyphs_scale_with_the_panel) { check_glyphs_scale(false); }
TEST(batched_glyphs_scale_with_the_panel) { check_glyphs_scale(true); }
TEST(imm_non_uniform_scale) { check_non_uniform(false); }
TEST(batched_non_uniform_scale) { check_non_uniform(true); }

TEST(hit_follows_nested_scale_and_rotation) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto parent = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(200), pixels(100)})
                        .with_absolute_position(200, 200)
                        .with_scale(2.f)
                        .with_rotation(90.f)
                        .with_debug_name("parent"));
  div(h.context(), mk(parent.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(40), pixels(20)})
          .with_absolute_position(10, 10)
          .with_debug_name("child"));
  h.layout_only();
  Entity &c = named(h, "child");
  // Pivot (300,250). Child centre in layout is (230,220): scaled about
  // the pivot that's (160,190), turned 90 degrees about it, (360,110).
  CHECK(afterhours::ui::detail::point_in_hit_rect(c, c.get<UIComponent>(), {360.f, 110.f}));
  CHECK(!afterhours::ui::detail::point_in_hit_rect(c, c.get<UIComponent>(), {230.f, 220.f}));
  const RectangleType b = transformed_bounds(c);
  CHECK_APPROX(b.width, 40.f);  // 20 tall, doubled, now across
  CHECK_APPROX(b.height, 80.f); // 40 wide, doubled, now down

  // A turned panel doesn't cover the corners of its own bounding box.
  ui_test::ImmTestHarness h2;
  h2.begin_frame();
  auto turned = div(h2.context(), mk(h2.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(100), pixels(100)})
                        .with_absolute_position(200, 200)
                        .with_scale(1.5f)
                        .with_rotation(45.f)
                        .with_debug_name("turned"));
  (void)turned;
  h2.layout_only();
  Entity &t = named(h2, "turned");
  const RectangleType tb = transformed_bounds(t);
  CHECK(afterhours::ui::detail::point_in_hit_rect(t, t.get<UIComponent>(), {250.f, 250.f}));
  CHECK(!afterhours::ui::detail::point_in_hit_rect(t, t.get<UIComponent>(),
                                   {tb.x + 3.f, tb.y + 3.f}));
}

TEST(scroll_and_scale_compose) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto parent = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(200), pixels(100)})
                        .with_absolute_position(100, 100)
                        .with_scale(2.f)
                        .with_origin(0.f, 0.f)
                        .with_debug_name("parent"));
  div(h.context(), mk(parent.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(40), pixels(20)})
          .with_absolute_position(10, 60)
          .with_debug_name("child"));
  h.layout_only();
  auto &sv = named(h, "parent").addComponent<HasScrollView>();
  sv.scroll_offset = {0.f, 30.f};
  Entity &c = named(h, "child");
  // Layout y=160, scrolled up 30 to 130, then doubled about (100,100):
  // the child occupies screen y 160..200, not the 220.. an unscaled
  // scroll offset applied after the scale would give.
  CHECK(afterhours::ui::detail::point_in_hit_rect(c, c.get<UIComponent>(), {160.f, 180.f}));
  CHECK(!afterhours::ui::detail::point_in_hit_rect(c, c.get<UIComponent>(), {160.f, 230.f}));
}

TEST(scaled_to_nothing_hits_nothing) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(100), pixels(100)})
          .with_absolute_position(100, 100)
          .with_scale(0.f)
          .with_custom_background(Color{255, 0, 0, 255})
          .with_debug_name("gone"));
  const auto cap = render(h, true);
  CHECK(ink_bounds(cap, Color{255, 0, 0, 255}).width == 0.f);
  Entity &e = named(h, "gone");
  CHECK(!afterhours::ui::detail::point_in_hit_rect(e, e.get<UIComponent>(), {150.f, 150.f}));
}

TEST(slider_drag_maps_through_a_scaled_panel) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto parent = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(220), pixels(60)})
                        .with_absolute_position(50, 50)
                        .with_scale(2.f)
                        .with_origin(0.f, 0.f)
                        .with_debug_name("parent"));
  float value = 0.f;
  slider(h.context(), mk(parent.ent(), 0), value,
         ComponentConfig{}
             .with_size({pixels(200), pixels(30)})
             .with_absolute_position(0, 15)
             .with_debug_name("scaled_slider"));
  h.layout_only();
  UIComponent *track = h.find("slider_background");
  CHECK(track != nullptr);
  if (!track)
    return;
  Entity &bg = UICollectionHolder::getEntityForID(track->id).asE();
  const RectangleType tr = track->rect();
  const float handle_w = tr.width * 0.25f;
  const float layout_x =
      tr.x + handle_w * 0.5f + 0.25f * (tr.width - handle_w);
  // Screen is layout doubled about (50,50).
  h.context().mouse.pos = {50.f + 2.f * (layout_x - 50.f),
                           50.f + 2.f * (tr.y + tr.height * 0.5f - 50.f)};
  h.context().mouse.just_pressed = true;
  bg.get<HasDragListener>().cb(bg);
  CHECK(std::fabs(bg.get<HasSliderState>().value - 0.25f) < 0.01f);
}

TEST(focus_ring_scales_with_the_widget) {
  ui_test::ImmTestHarness h;
  build_scaled(h);
  h.layout_only();
  h.context().visual_focus_id = named(h, "child").id;
  const auto cap = render(h, true);
  int ring_rows = 0;
  for (int y = 60; y < 90; ++y) {
    const Color c = pixel_at(cap, 130, y);
    if (c.b > 150 && c.r > 80) // the focus colour, not panel or child
      ++ring_rows;
  }
  // The theme's ring is a few pixels; under a 2x panel it's twice that,
  // and it lands on the child's doubled edge rather than its layout one.
  CHECK(ring_rows >= 5);
}

TEST(motion_drives_scale_x_and_scale_y_apart) {
  ui_test::ImmTestHarness h;
  const auto build = [&] {
    h.begin_frame();
    ComponentConfig cfg;
    cfg.with_size({pixels(100), pixels(100)})
        .with_absolute_position(100, 100)
        .with_origin(0.f, 0.f)
        .with_custom_background(Color{255, 0, 0, 255})
        .with_debug_name("card");
    cfg.with(ui_motion::on_appear(
        {.scale_x = {1.f, 2.f}, .scale_y = {1.f, 0.5f}},
        motion::ease(1.f, motion::linear())));
    div(h.context(), mk(h.root(), 0), cfg);
    h.layout_only();
  };
  build();
  Entity &e = named(h, "card");
  CHECK(e.has<motion::HasTracks>());
  e.get<motion::HasTracks>().advance(0.5f);
  build();
  const auto &mods = named(h, "card").get<HasUIModifiers>();
  CHECK(std::fabs(mods.scale_x - 1.5f) < 0.02f);
  CHECK(std::fabs(mods.scale_y - 0.75f) < 0.02f);
  e.get<motion::HasTracks>().advance(1.f);
  build();
  const RectangleType b = transformed_bounds(named(h, "card"));
  CHECK_APPROX(b.width, 200.f);
  CHECK_APPROX(b.height, 50.f);
}

TEST(transform2d_arithmetic) {
  const Transform2D t = Transform2D::translation(10, 20) *
                        Transform2D::scaling(2, 3);
  const Vector2Type p = t.map({5, 5});
  CHECK(p.x == 20.f && p.y == 35.f); // scale first, then move
  CHECK(t.inverse()->map(p).x == 5.f);
  CHECK(!Transform2D::scaling(0, 1).inverse().has_value());
  CHECK(Transform2D{}.is_affine() && Transform2D{}.is_identity());
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("subtree scale");
  graphics::shutdown();
  return result;
}
