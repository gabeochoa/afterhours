#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
const Color MARK{220, 40, 40, 255};

ComponentConfig cover(float x, bool tilted) {
  ComponentConfig c = ComponentConfig{}
                          .with_size({pixels(220), pixels(330)})
                          .with_absolute_position(x, 110)
                          .with_custom_background(Color{36, 78, 82, 255});
  if (tilted)
    c.with_origin(0.f, 0.5f).with_perspective(6.f, -34.f, 760.f);
  return c;
}

void cover_content(ImmTestHarness &h, Entity &panel) {
  button(h.context(), mk(panel, 0),
         ComponentConfig{"Open"}
             .with_size({pixels(90), pixels(42)})
             .with_absolute_position(65, 238)
             .with_custom_background(MARK)
             .with_custom_text_color(Color{255, 240, 230, 255})
             .with_auto_text_color(false)
             .with_rounded_corners(RoundedCorners().all_round())
             .with_roundness(0.3f)
             .with_font_size(pixels(19.f))
             .with_debug_name("open"));
}

std::optional<RGBACapture> render(ImmTestHarness &h, bool batched) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(Color{226, 216, 192, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  return capture_render_texture_rgba(graphics::get_render_texture());
}

Color pixel(const RGBACapture &cap, Vector2Type p) {
  const int x = static_cast<int>(p.x), y = static_cast<int>(p.y);
  const size_t i = (static_cast<size_t>(y) * cap.width + x) * 4;
  return Color{cap.pixels[i], cap.pixels[i + 1], cap.pixels[i + 2],
               cap.pixels[i + 3]};
}

bool is_mark(Color c) { return c.r > 170 && c.g < 90 && c.b < 90; }

// The button's flat centre in a panel at x, from cover_content's numbers.
Vector2Type button_centre(float x) { return {x + 110.f, 110.f + 259.f}; }
} // namespace

TEST(projection_round_trips_and_foreshortens) {
  const RectangleType rect{100, 100, 220, 330};
  PerspectiveTransform t{6.f, -34.f, 760.f, 0.f, 0.5f};
  for (Vector2Type p : {Vector2Type{100, 100}, Vector2Type{210, 265},
                        Vector2Type{320, 430}, Vector2Type{320, 100}}) {
    auto screen = perspective_project(rect, t, p);
    CHECK(screen.has_value());
    auto back = perspective_unproject(rect, t, *screen);
    CHECK(back.has_value());
    if (back) {
      CHECK_APPROX(back->x, p.x);
      CHECK_APPROX(back->y, p.y);
    }
  }
  // The hinge stays put and the panel foreshortens.
  auto hinge = perspective_project(rect, t, {100, 265});
  CHECK_APPROX(hinge->x, 100.f);
  auto top = perspective_project(rect, t, {320, 100});
  auto bottom = perspective_project(rect, t, {320, 430});
  CHECK(top->x - 100.f < 220.f);
  CHECK(bottom->y - top->y > 330.f);
  // Identity and the two refusals.
  PerspectiveTransform flat{};
  CHECK_APPROX(perspective_project(rect, flat, {210, 265})->x, 210.f);
  PerspectiveTransform edge{0.f, 90.f, 760.f, 0.f, 0.5f};
  CHECK(!perspective_unproject(rect, edge, {100, 265}).has_value());
  PerspectiveTransform close{0.f, -80.f, 100.f, 0.f, 0.5f};
  CHECK(!perspective_project(rect, close, {320, 265}).has_value());
}

TEST(clicks_land_where_the_child_looks) {
  ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0), cover(380, true));
  cover_content(h, panel.ent());
  h.layout_only();
  UIComponent *btn = h.find("open");
  CHECK(btn != nullptr);
  if (!btn)
    return;
  Entity &ent = UICollectionHolder::getEntityForID(btn->id).asE();
  const RectangleType flat_rect = ui::detail::perspective_flat_rect(panel.ent());
  const auto &t = panel.ent().get<HasPerspective>().transform;
  auto screen = perspective_project(flat_rect, t, button_centre(380));
  CHECK(screen.has_value());
  CHECK(ui::detail::point_in_hit_rect(ent, *btn, {screen->x, screen->y}));
  // Not where the button sits in layout, and not just outside the quad.
  CHECK(!ui::detail::point_in_hit_rect(
      ent, *btn, {button_centre(380).x + 40.f, button_centre(380).y}));
  CHECK(!ui::detail::point_in_hit_rect(ent, *btn, {760.f, 60.f}));
}

void check_pixels(bool batched) {
  ImmTestHarness h;
  h.begin_frame();
  auto flat_panel = div(h.context(), mk(h.root(), 0), cover(60, false));
  cover_content(h, flat_panel.ent());
  auto panel = div(h.context(), mk(h.root(), 1), cover(400, true));
  cover_content(h, panel.ent());
  auto cap = render(h, batched);
  CHECK(cap.has_value());
  if (!cap)
    return;
  const auto &t = panel.ent().get<HasPerspective>().transform;
  const RectangleType rect = ui::detail::perspective_flat_rect(panel.ent());
  auto moved = perspective_project(rect, t, button_centre(400));
  CHECK(moved.has_value());
  // Sample off the button's text, still well inside its fill.
  auto inside = perspective_project(rect, t, {400 + 78.f, 110 + 259.f});
  CHECK(is_mark(pixel(*cap, *inside)));
  CHECK(is_mark(pixel(*cap, {60 + 78.f, 110 + 259.f})));
  CHECK(!is_mark(pixel(*cap, {400 + 150.f, 110 + 259.f})));
  Color bg = pixel(*cap, {400 + 240.f, 275.f});
  CHECK(bg.r > 200 && bg.g > 190);
}

TEST(tilted_subtree_reaches_the_frame_imm) { check_pixels(false); }
TEST(tilted_subtree_reaches_the_frame_batched) { check_pixels(true); }

TEST(no_perspective_no_component_and_overrides_forward_it) {
  ImmTestHarness h;
  auto plain = div(h.context(), mk(h.root(), 0), cover(60, false));
  CHECK(!plain.ent().has<HasPerspective>());
  ComponentConfig over{};
  over.with_perspective(6.f, -34.f, 760.f);
  ComponentConfig merged = ComponentConfig{}.apply_overrides(over);
  CHECK(merged.perspective.has_value());
  CHECK_APPROX(merged.perspective->rotate_y_deg, -34.f);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("perspective subtree");
  graphics::shutdown();
  return result;
}
