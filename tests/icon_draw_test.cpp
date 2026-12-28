#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>

#include <filesystem>
#include <fstream>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
// The send arrow hanabi had to paint in on_draw_fg, as a callback.
void arrow_up(const IconDrawContext &icon) {
  const RectangleType r = icon.rect;
  const float cx = r.x + r.width / 2.f;
  const float t = std::max(1.5f, r.width * 0.12f);
  const Color c = icon.hovered && !icon.disabled
                      ? colors::lighten(icon.color, 0.25f)
                      : icon.color;
  draw_line_ex({cx, r.y + r.height * 0.88f}, {cx, r.y + r.height * 0.14f}, t,
               c);
  draw_line_ex({r.x + r.width * 0.14f, r.y + r.height * 0.46f},
               {cx, r.y + r.height * 0.12f}, t, c);
  draw_line_ex({r.x + r.width * 0.86f, r.y + r.height * 0.46f},
               {cx, r.y + r.height * 0.12f}, t, c);
}
void check_mark(const IconDrawContext &icon) {
  const RectangleType r = icon.rect;
  const float t = std::max(1.5f, r.width * 0.12f);
  draw_line_ex({r.x + r.width * 0.10f, r.y + r.height * 0.55f},
               {r.x + r.width * 0.40f, r.y + r.height * 0.85f}, t,
               icon.color);
  draw_line_ex({r.x + r.width * 0.40f, r.y + r.height * 0.85f},
               {r.x + r.width * 0.92f, r.y + r.height * 0.18f}, t,
               icon.color);
}
void render(ImmTestHarness &h) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{16, 19, 26, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
}
} // namespace

TEST(drawn_icon_alone_centres_and_names_the_button) {
  ImmTestHarness h;
  h.begin_frame();
  auto btn = button(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(38.f), pixels(38.f)})
                        .with_icon_draw(arrow_up, "Send")
                        .with_icon_size(ComponentSize{pixels(16.f), pixels(16.f)})
                        .with_debug_name("send"));
  h.layout_only();
  UIComponent *icon = h.find("btn_icon");
  CHECK(icon != nullptr);
  if (icon) {
    const auto b = btn.cmp().rect();
    const auto r = icon->rect();
    CHECK_APPROX(r.x + r.width / 2.f, b.x + b.width / 2.f);
    CHECK_APPROX(r.y + r.height / 2.f, b.y + b.height / 2.f);
    CHECK_APPROX(r.width, 16.f);
  }
  CHECK(btn.ent().has<HasAccessibility>());
  if (btn.ent().has<HasAccessibility>())
    CHECK(btn.ent().get<HasAccessibility>().name == "Send");
}

TEST(drawn_icon_gets_the_controls_state_and_colour) {
  ImmTestHarness h;
  h.begin_frame();
  std::vector<IconDrawContext> seen;
  auto capture = [&](const IconDrawContext &icon) { seen.push_back(icon); };
  const Color ink{200, 220, 255, 255};
  auto btn = button(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(40.f), pixels(40.f)})
                        .with_custom_background(Color{40, 48, 80, 255})
                        .with_custom_text_color(ink)
                        .with_icon_draw(capture, "Send")
                        .with_debug_name("send"));
  h.layout_only();
  h.context().set_hot(btn.id());
  render(h);
  CHECK(seen.size() == 1);
  if (seen.size() == 1) {
    CHECK(seen[0].hovered);
    CHECK(!seen[0].disabled);
    CHECK(seen[0].color.r == ink.r && seen[0].color.g == ink.g &&
          seen[0].color.b == ink.b);
    CHECK(seen[0].rect.width > 0.f);
  }
}

TEST(disabled_drawn_icon_darkens_like_a_label) {
  ImmTestHarness h;
  h.begin_frame();
  std::vector<IconDrawContext> seen;
  auto capture = [&](const IconDrawContext &icon) { seen.push_back(icon); };
  button(h.context(), mk(h.root(), 0),
         ComponentConfig{}
             .with_size(ComponentSize{pixels(40.f), pixels(40.f)})
             .with_custom_text_color(Color{200, 200, 200, 255})
             .with_disabled(true)
             .with_icon_draw(capture, "Send")
             .with_debug_name("send"));
  h.layout_only();
  render(h);
  CHECK(seen.size() == 1);
  if (seen.size() == 1) {
    CHECK(seen[0].disabled);
    CHECK(seen[0].color.r < 200);
  }
}

TEST(icon_draw_survives_apply_overrides_and_beats_a_texture) {
  ComponentConfig over;
  over.with_icon_draw(arrow_up, "Send");
  ComponentConfig base;
  base.apply_overrides_from(over);
  CHECK(static_cast<bool>(base.icon_draw));
  CHECK(base.has_icon());

  ImmTestHarness h;
  h.begin_frame();
  std::vector<IconDrawContext> seen;
  button(h.context(), mk(h.root(), 0),
         ComponentConfig{}
             .with_size(ComponentSize{pixels(40.f), pixels(40.f)})
             .with_icon(TextureType{64, 48}, {0, 0, 64, 64})
             .with_icon_draw([&](const IconDrawContext &i) {
               seen.push_back(i);
             }, "Send")
             .with_debug_name("both"));
  h.layout_only();
  render(h);
  CHECK(seen.size() == 1);
}

TEST(icon_with_a_label_goes_to_its_side) {
  ImmTestHarness h;
  h.begin_frame();
  auto btn = button(h.context(), mk(h.root(), 0),
                    ComponentConfig{"Done"}
                        .with_size(ComponentSize{pixels(160.f), pixels(40.f)})
                        .with_icon_draw(check_mark)
                        .with_icon_size(ComponentSize{pixels(16.f), pixels(16.f)})
                        .with_debug_name("done"));
  h.layout_only();
  UIComponent *icon = h.find("btn_icon");
  CHECK(icon != nullptr);
  if (icon)
    CHECK(icon->rect().x < btn.cmp().rect().x + btn.cmp().rect().width / 2.f);
}

TEST(render_drawn_icons_to_png) {
  ImmTestHarness h;
  h.begin_frame();
  auto screen = div(
      h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(800.f), pixels(600.f)})
          .with_custom_background(Color{16, 19, 26, 255})
          .with_flex_direction(FlexDirection::Column)
          .with_padding(Padding::all(pixels(40.f)))
          .with_gap(pixels(28.f))
          .with_debug_name("shot_root"));
  div(h.context(), mk(screen.ent(), 90),
      ComponentConfig{}
          .with_label("Drawn icons, no atlas")
          .with_size(ComponentSize{pixels(460.f), pixels(32.f)})
          .with_custom_text_color(Color{238, 242, 250, 255})
          .with_font_size(pixels(26.f)));

  // A composer strip: the 19px-class send circle from the friction log,
  // grown up enough to see, plus its disabled twin.
  auto strip = div(h.context(), mk(screen.ent(), 1),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(700.f), pixels(86.f)})
                       .with_custom_background(Color{28, 33, 45, 255})
                       .with_rounded_corners(std::bitset<4>(0b1111))
                       .with_corner_radius(18.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_align_items(AlignItems::Center)
                       .with_padding(Padding::horizontal(pixels(22.f)))
                       .with_gap(pixels(18.f)));
  div(h.context(), mk(strip.ent(), 0),
      ComponentConfig{}
          .with_label("Ship the badge, then the icons")
          .with_size(ComponentSize{pixels(430.f), pixels(24.f)})
          .with_custom_text_color(Color{215, 222, 238, 255})
          .with_font_size(pixels(17.f)));
  button(h.context(), mk(strip.ent(), 1),
         ComponentConfig{}
             .with_size(ComponentSize{pixels(44.f), pixels(44.f)})
             .with_custom_background(Color{52, 110, 240, 255})
             .with_custom_text_color(Color{255, 255, 255, 255})
             .with_rounded_corners(std::bitset<4>(0b1111))
             .with_corner_radius(22.f)
             .with_icon_draw(arrow_up, "Send")
             .with_icon_size(ComponentSize{pixels(19.f), pixels(19.f)})
             .with_debug_name("shot_send"));
  button(h.context(), mk(strip.ent(), 2),
         ComponentConfig{}
             .with_size(ComponentSize{pixels(44.f), pixels(44.f)})
             .with_custom_background(Color{52, 110, 240, 255})
             .with_custom_text_color(Color{255, 255, 255, 255})
             .with_rounded_corners(std::bitset<4>(0b1111))
             .with_corner_radius(22.f)
             .with_disabled(true)
             .with_icon_draw(arrow_up, "Send, unavailable")
             .with_icon_size(ComponentSize{pixels(19.f), pixels(19.f)})
             .with_debug_name("shot_send_disabled"));

  auto row = div(h.context(), mk(screen.ent(), 2),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(700.f), pixels(70.f)})
                     .with_flex_direction(FlexDirection::Row)
                     .with_align_items(AlignItems::Center)
                     .with_gap(pixels(18.f)));
  button(h.context(), mk(row.ent(), 0),
         ComponentConfig{"Done"}
             .with_size(ComponentSize{pixels(170.f), pixels(46.f)})
             .with_custom_background(Color{24, 90, 62, 255})
             .with_custom_text_color(Color{225, 250, 235, 255})
             .with_rounded_corners(std::bitset<4>(0b1111))
             .with_corner_radius(10.f)
             .with_font_size(pixels(16.f))
             .with_padding(Padding::horizontal(pixels(16.f)))
             .with_icon_draw(check_mark)
             .with_icon_size(ComponentSize{pixels(18.f), pixels(18.f)})
             .with_debug_name("shot_done"));
  div(h.context(), mk(row.ent(), 1),
      ComponentConfig{}
          .with_label("icon + label, one colour answer")
          .with_size(ComponentSize{pixels(360.f), pixels(22.f)})
          .with_custom_text_color(Color{150, 162, 185, 255})
          .with_font_size(pixels(15.f)));
  h.layout_only();
  render(h);

  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::filesystem::create_directories("/tmp/ah-wm-ui-shots");
  const std::filesystem::path out = "/tmp/ah-wm-ui-shots/wm-icon-draw.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 1000);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("icon draw");
  graphics::shutdown();
  return result;
}
