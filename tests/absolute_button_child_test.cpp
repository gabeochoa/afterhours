#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <cmath>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

constexpr Color ARROW_BG{178, 62, 48, 255};
constexpr Color BUTTON_BG{238, 228, 199, 255};

struct Scene {
  EntityID button_id = -1;
  EntityID arrow_id = -1;
};

Scene build_back_button(ui_test::ImmTestHarness &h) {
  h.begin_frame();
  auto back = button(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_label("Back")
                         .with_size(ComponentSize{pixels(380), pixels(96)})
                         .with_absolute_position(180, 200)
                         .with_custom_background(BUTTON_BG)
                         .with_border(Color{110, 92, 64, 255}, 2.f)
                         .with_corner_radius(10.f)
                         .with_font_size(pixels(28))
                         .with_debug_name("back_button"));
  auto arrow = div(h.context(), mk(back.ent(), 0),
                   ComponentConfig{}
                       .with_label("<")
                       .with_size(ComponentSize{pixels(44), pixels(36)})
                       .with_absolute_position()
                       .with_translate(12.f, 10.f)
                       .with_custom_background(ARROW_BG)
                       .with_custom_text_color(Color{255, 255, 255, 255})
                       .with_alignment(TextAlignment::Center)
                       .with_font_size(pixels(26))
                       .with_skip_tabbing(true)
                       .with_debug_name("back_arrow"));
  h.layout_only();
  return {back.ent().id, arrow.ent().id};
}

RectangleType rect_of(EntityID id) {
  return UICollectionHolder::getEntityForID(id).asE().get<UIComponent>().rect();
}

Color pixel_at(const RGBACapture &cap, int x, int y) {
  const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(cap.width) +
                      static_cast<size_t>(x)) * 4;
  return Color{cap.pixels[off], cap.pixels[off + 1], cap.pixels[off + 2],
               cap.pixels[off + 3]};
}

bool near_color(Color a, Color b, int tol = 14) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol &&
         std::abs(a.b - b.b) <= tol;
}

} // namespace

TEST(arrow_lands_at_declared_spot_in_labelled_button) {
  ui_test::ImmTestHarness h;
  const Scene s = build_back_button(h);
  const RectangleType btn = rect_of(s.button_id);
  const RectangleType arrow = rect_of(s.arrow_id);
  // Default padding must be present, or this proves nothing.
  const auto &cmp =
      UICollectionHolder::getEntityForID(s.button_id).asE().get<UIComponent>();
  CHECK(cmp.computed_padd[Axis::left] > 8.f);
  CHECK(cmp.computed_padd[Axis::top] > 8.f);
  CHECK_APPROX(arrow.x, btn.x + 12.f);
  CHECK_APPROX(arrow.y, btn.y + 10.f);
  CHECK_APPROX(arrow.width, 44.f);
  CHECK_APPROX(arrow.height, 36.f);
}

TEST(explicit_padding_and_trailing_anchor_use_button_box) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto btn = button(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_label("Back")
                        .with_size(ComponentSize{pixels(200), pixels(80)})
                        .with_absolute_position(100, 60)
                        .with_padding(Padding::all(pixels(24)))
                        .with_debug_name("padded"));
  auto corner = div(h.context(), mk(btn.ent(), 0),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(20), pixels(20)})
                        .with_absolute_position(0, 0)
                        .with_debug_name("corner"));
  auto trail = div(h.context(), mk(btn.ent(), 1),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(30), pixels(20)})
                       .with_absolute_position(AbsoluteAnchor::TrailingBottom,
                                               pixels(8), pixels(6))
                       .with_debug_name("trail"));
  auto half = div(h.context(), mk(btn.ent(), 2),
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(10), pixels(10)})
                      .with_absolute_position(percent(0.25f), percent(0.25f))
                      .with_debug_name("half"));
  h.layout_only();
  CHECK_APPROX(rect_of(corner.ent().id).x, 100.f);
  CHECK_APPROX(rect_of(corner.ent().id).y, 60.f);
  const RectangleType t = rect_of(trail.ent().id);
  CHECK_APPROX(t.x + t.width, 300.f - 8.f);
  CHECK_APPROX(t.y + t.height, 140.f - 6.f);
  CHECK_APPROX(rect_of(half.ent().id).x, 150.f);
  CHECK_APPROX(rect_of(half.ent().id).y, 80.f);
}

TEST(flow_children_and_plain_containers_keep_the_content_box) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto btn = button(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(200), pixels(80)})
                        .with_absolute_position(100, 60)
                        .with_padding(Padding::all(pixels(24)))
                        .with_debug_name("padded"));
  auto flow = div(h.context(), mk(btn.ent(), 0),
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(40), pixels(20)})
                      .with_debug_name("flow"));
  auto panel = div(h.context(), mk(h.root(), 1),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(200), pixels(100)})
                       .with_absolute_position(100, 200)
                       .with_padding(Padding::all(pixels(20)))
                       .with_debug_name("panel"));
  auto abs = div(h.context(), mk(panel.ent(), 0),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(20), pixels(20)})
                     .with_absolute_position(0, 0)
                     .with_debug_name("panel_abs"));
  h.layout_only();
  CHECK_APPROX(rect_of(flow.ent().id).x, 124.f);
  CHECK_APPROX(rect_of(flow.ent().id).y, 84.f);
  CHECK_APPROX(rect_of(abs.ent().id).x, 120.f);
  CHECK_APPROX(rect_of(abs.ent().id).y, 220.f);
}

TEST(rendered_arrow_and_its_label_sit_inside_the_declared_box) {
  ui_test::ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  const Scene s = build_back_button(h);
  const RectangleType btn = rect_of(s.button_id);
  const RectangleType arrow = rect_of(s.arrow_id);
  graphics::begin_frame();
  graphics::clear_background(Color{52, 66, 58, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;
  CHECK(near_color(pixel_at(*capture, static_cast<int>(arrow.x) + 5,
                            static_cast<int>(arrow.y) + 5),
                   ARROW_BG));
  CHECK(near_color(pixel_at(*capture, static_cast<int>(btn.x) + 6,
                            static_cast<int>(btn.y) + 5),
                   BUTTON_BG));
  int label_pixels = 0;
  for (int y = static_cast<int>(arrow.y);
       y < static_cast<int>(arrow.y + arrow.height); ++y)
    for (int x = static_cast<int>(arrow.x);
         x < static_cast<int>(arrow.x + arrow.width); ++x)
      if (pixel_at(*capture, x, y).r > 200 && pixel_at(*capture, x, y).g > 200)
        ++label_pixels;
  CHECK(label_pixels > 10);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("absolute button child");
  graphics::shutdown();
  return result;
}
