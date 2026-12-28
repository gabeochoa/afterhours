// final_rect_test.cpp
//
// One helper for where an element's pixels are, shared by the inspector, the
// debug overlay and dump_ui. The cases that matter are the ones where the old
// tools disagreed with the screen: a translated flow button, a child of a
// translated parent, and a turned element whose rect can't carry its angle.
//
// Set AH_SHOT_PATH to also render the real LayoutInspector over a translated
// button and write a PNG there. Unset, nothing is written.

#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/debug_overlay.h>
#include <afterhours/src/plugins/ui/layout_inspector.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {

const char *shot_path = nullptr;

void check_rect(RectangleType r, float x, float y, float width, float height) {
  CHECK_APPROX(r.x, x);
  CHECK_APPROX(r.y, y);
  CHECK_APPROX(r.width, width);
  CHECK_APPROX(r.height, height);
}

Entity &named(ImmTestHarness &h, const char *name) {
  UIComponent *cmp = h.find(name);
  return UICollectionHolder::getEntityForID(cmp->id).asE();
}

} // namespace

TEST(translated_flow_element_reports_where_it_drew) {
  ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size({pixels(400), pixels(300)})
                       .with_padding(Padding::all(pixels(20)))
                       .with_flex_direction(FlexDirection::Column)
                       .with_gap(pixels(10)));
  button(h.context(), mk(panel.ent(), 0),
         ComponentConfig{}.with_label("First").with_size(
             {pixels(200), pixels(40)}));
  button(h.context(), mk(panel.ent(), 1),
         ComponentConfig{}
             .with_label("Moved")
             .with_size({pixels(200), pixels(40)})
             .with_translate(60.f, 25.f)
             .with_debug_name("moved"));
  h.layout_only();
  Entity &ent = named(h, "moved");
  // Layout never heard about the translate, which is the point of keeping it.
  check_rect(ent.get<UIComponent>().rect(), 20.f, 70.f, 200.f, 40.f);
  check_rect(final_rect(ent), 80.f, 95.f, 200.f, 40.f);
}

// An absolute offset became layout position during component init, so there's
// no modifier left to apply. Applying it here as well is the duplicate
// translate break-ross already paid for once.
TEST(absolute_element_is_not_moved_twice) {
  ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(200), pixels(80)})
          .with_absolute_position(150.f, 90.f)
          .with_debug_name("absolute"));
  h.layout_only();
  Entity &ent = named(h, "absolute");
  check_rect(ent.get<UIComponent>().rect(), 150.f, 90.f, 200.f, 80.f);
  check_rect(final_rect(ent), 150.f, 90.f, 200.f, 80.f);
}

TEST(unmoved_element_keeps_its_layout_rect) {
  ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(200), pixels(80)})
          .with_absolute_position(40.f, 30.f)
          .with_debug_name("plain"));
  h.layout_only();
  Entity &ent = named(h, "plain");
  const RectangleType layout = ent.get<UIComponent>().rect();
  const RectangleType drawn = final_rect(ent);
  CHECK(layout.x == drawn.x && layout.y == drawn.y &&
        layout.width == drawn.width && layout.height == drawn.height);
  CHECK(!ui::detail::rects_differ(layout, drawn));
}

// The old get_final_rect stopped at the element's own modifiers, so a child
// of a moved parent still pointed at empty space. Both spellings now compose
// the chain the renderer composes.
TEST(ancestor_transforms_reach_the_child) {
  ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size({pixels(400), pixels(300)})
                       .with_padding(Padding::all(pixels(20)))
                       .with_translate(50.f, 30.f));
  button(h.context(), mk(panel.ent(), 0),
         ComponentConfig{}
             .with_label("Child")
             .with_size({pixels(200), pixels(40)})
             .with_debug_name("child"));
  h.layout_only();
  Entity &ent = named(h, "child");
  check_rect(ent.get<UIComponent>().rect(), 20.f, 20.f, 200.f, 40.f);
  check_rect(final_rect(ent), 70.f, 50.f, 200.f, 40.f);
  check_rect(get_final_rect(ent, ent.get<UIComponent>()), 70.f, 50.f, 200.f,
             40.f);
}

TEST(scale_grows_the_box_about_its_origin) {
  ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(100), pixels(40)})
          .with_absolute_position(100.f, 100.f)
          .with_scale(2.f)
          .with_debug_name("scaled"));
  h.layout_only();
  check_rect(final_rect(named(h, "scaled")), 50.f, 80.f, 200.f, 80.f);
}

// A rect can't carry an angle, so the promise is bounds. A quarter turn swaps
// the extents about the same center, which is exactly the box the turned
// element occupies.
TEST(rotation_reports_the_bounds_holding_the_element) {
  ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(100), pixels(40)})
          .with_absolute_position(100.f, 100.f)
          .with_rotation(90.f)
          .with_debug_name("turned"));
  div(h.context(), mk(h.root(), 1),
      ComponentConfig{}
          .with_size({pixels(100), pixels(40)})
          .with_absolute_position(300.f, 100.f)
          .with_rotation(45.f)
          .with_debug_name("tilted"));
  h.layout_only();
  check_rect(final_rect(named(h, "turned")), 130.f, 70.f, 40.f, 100.f);
  const RectangleType tilted = final_rect(named(h, "tilted"));
  // (100 + 40) / sqrt(2), still centered on the element's own center.
  CHECK_APPROX(tilted.width, 98.99f);
  CHECK_APPROX(tilted.height, 98.99f);
  CHECK_APPROX(tilted.x + tilted.width * 0.5f, 350.f);
  CHECK_APPROX(tilted.y + tilted.height * 0.5f, 120.f);
}

TEST(dump_ui_carries_both_rects_only_when_something_moved) {
  ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size({pixels(400), pixels(300)})
                       .with_padding(Padding::all(pixels(20)))
                       .with_flex_direction(FlexDirection::Column)
                       .with_gap(pixels(10))
                       .with_debug_name("panel"));
  button(h.context(), mk(panel.ent(), 0),
         ComponentConfig{}
             .with_label("Still")
             .with_size({pixels(200), pixels(40)})
             .with_debug_name("still"));
  button(h.context(), mk(panel.ent(), 1),
         ComponentConfig{}
             .with_label("Moved")
             .with_size({pixels(200), pixels(40)})
             .with_translate(60.f, 25.f)
             .with_debug_name("moved"));
  h.layout_only();

  std::string xml;
  testing::ui_commands::dump_ui_node(xml, named(h, "panel"), 0);
  printf("%s\n", xml.c_str());
  // x/y/w/h stay the screen rect every existing reader expects.
  CHECK(xml.find("name=\"moved\" x=\"80\" y=\"95\" w=\"200\" h=\"40\"") !=
        std::string::npos);
  CHECK(xml.find("layout_x=\"20\" layout_y=\"70\" layout_w=\"200\" "
                 "layout_h=\"40\"") != std::string::npos);
  // One moved node, one set of layout attributes.
  const size_t first = xml.find("layout_x=");
  CHECK(first != std::string::npos);
  CHECK(xml.find("layout_x=", first + 1) == std::string::npos);
}

// The debug systems compile with their drawing paths instantiated, which is
// the part no rect assertion reaches.
TEST(debug_systems_instantiate) {
  LayoutInspector<TestInputAction> inspector(TestInputAction::None);
  LayoutDebugOverlay<TestInputAction> overlay(TestInputAction::None);
  CHECK(!inspector.enabled);
  CHECK(!overlay.enabled);
}

namespace {

void build_shot(ImmTestHarness &h) {
  auto &ctx = h.context();
  div(ctx, mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(1280), pixels(720)})
          .with_background(Theme::Usage::Background)
          .with_corner_radius(0.f));
  auto panel = div(ctx, mk(h.root(), 1),
                   ComponentConfig{}
                       .with_size({pixels(800), pixels(590)})
                       .with_absolute_position(50.f, 60.f)
                       .with_flex_direction(FlexDirection::Column)
                       .with_no_wrap()
                       .with_padding(Padding::all(pixels(28)))
                       .with_gap(pixels(14))
                       .with_background(Theme::Usage::Surface)
                       .with_border(ctx.theme.subtle_border(), 1.f)
                       .with_corner_radius(16.f)
                       .with_debug_name("art_shop"));
  div(ctx, mk(panel.ent(), 0),
      ComponentConfig{}
          .with_label("Art shop")
          .with_size({percent(1.f), pixels(38)})
          .with_font_size(pixels(30.f)));
  div(ctx, mk(panel.ent(), 1),
      ComponentConfig{}
          .with_label("One button carries with_translate(380, 36)")
          .with_size({percent(1.f), pixels(24)})
          .with_font_size(pixels(18.f))
          .with_text_color(Theme::Usage::FontMuted));
  const char *stock[] = {"Canvas roll  ·  40 coins", "Fan brush  ·  25 coins",
                         "Titanium white  ·  18 coins",
                         "Wooden easel  ·  120 coins"};
  for (int i = 0; i < 4; ++i) {
    ComponentConfig config = ComponentConfig{}
                                 .with_label(stock[i])
                                 .with_size({pixels(330), pixels(60)})
                                 .with_font_size(pixels(19.f))
                                 .with_background(i == 1
                                                      ? Theme::Usage::Success
                                                      : Theme::Usage::Secondary)
                                 .with_corner_radius(10.f)
                                 .with_debug_name(i == 1 ? "fan_brush" : "");
    if (i == 1)
      config.with_translate(380.f, 36.f);
    button(ctx, mk(panel.ent(), 10 + i), config);
  }
  div(ctx, mk(panel.ent(), 2),
      ComponentConfig{}
          .with_label("Dashed is where layout put it. The solid outline is "
                      "where it drew.")
          .with_size({percent(1.f), pixels(44)})
          .with_font_size(pixels(18.f))
          .with_text_color(Theme::Usage::FontMuted));
}

} // namespace

TEST(render_the_inspector_when_a_screenshot_is_requested) {
  if (!shot_path)
    return;
  ImmTestHarness h;
  h.context().screen_width = 1280.f;
  h.context().screen_height = 720.f;
  auto &root = h.root().get<UIComponent>();
  root.set_desired_width(pixels(1280));
  root.set_desired_height(pixels(720));
  if (auto *res = EntityHelper::get_singleton_cmp<
          window_manager::ProvidesCurrentResolution>())
    res->current_resolution = {1280, 720};
  EntityHelper::registerSingleton<UIContext<TestInputAction>>(
      h.context_entity());
  h.begin_frame();
  build_shot(h);
  h.layout_only(false, {1280, 720});

  Entity &moved = named(h, "fan_brush");
  const RectangleType layout = moved.get<UIComponent>().rect();
  const RectangleType drawn = final_rect(moved);
  CHECK_APPROX(drawn.x - layout.x, 380.f);
  CHECK_APPROX(drawn.y - layout.y, 36.f);

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(h.context().theme.background);
  RenderImm<TestInputAction>{}.for_each_with_derived(h.root(), h.context(),
                                                      fonts, 0.f);
  // The inspector itself, not a drawing of what it ought to look like.
  LayoutInspector<TestInputAction> inspector(TestInputAction::None);
  inspector.enabled = true;
  inspector.selected_id = moved.id;
  inspector.once(0.f);
  graphics::end_frame();

  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::filesystem::create_directories(
      std::filesystem::path(shot_path).parent_path());
  std::ofstream file(shot_path, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(shot_path) > 1000);
}

int main() {
  shot_path = std::getenv("AH_SHOT_PATH");
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 1280;
  config.height = 720;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("final rect");
  graphics::shutdown();
  return result;
}
