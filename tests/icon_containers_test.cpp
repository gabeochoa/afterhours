// with_icon on div, label, sprite and button, through one sizing path.
// Geometry first, then a real raylib frame whose pixels are sampled and,
// with --shot <path>, saved as the screenshot.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <cstring>
#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
std::string shot_path;

texture_manager::Texture compass_texture() {
  auto img = raylib::GenImageColor(48, 48, Color{0, 0, 0, 0});
  raylib::ImageDrawCircle(&img, 24, 24, 22, Color{212, 160, 55, 255});
  raylib::ImageDrawCircle(&img, 24, 24, 17, Color{70, 52, 32, 255});
  raylib::ImageDrawTriangle(&img, {24, 6}, {19, 24}, {29, 24},
                            Color{240, 220, 170, 255});
  raylib::ImageDrawTriangle(&img, {24, 42}, {29, 24}, {19, 24},
                            Color{180, 70, 50, 255});
  auto tex = raylib::LoadTextureFromImage(img);
  raylib::UnloadImage(img);
  return tex;
}

ComponentConfig boxed(float w, float h) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(w), pixels(h)})
      .with_padding(Padding::all(pixels(10.f)));
}

Rectangle icon_rect(ImmTestHarness &h, const std::string &name = "icon") {
  h.layout_only();
  UIComponent *icon = h.find(name);
  CHECK(icon != nullptr);
  return icon ? icon->rect() : Rectangle{};
}

bool centred_in(Rectangle r, Rectangle box) {
  return std::fabs(r.x + r.width / 2 - (box.x + box.width / 2)) < 1.5f &&
         std::fabs(r.y + r.height / 2 - (box.y + box.height / 2)) < 1.5f;
}
} // namespace

TEST(div_carries_a_left_icon_at_the_shared_size) {
  ImmTestHarness h;
  auto tex = compass_texture();
  auto row = div(h.context(), mk(h.root(), 0),
                 boxed(240, 50).with_icon(tex, {0, 0, 48, 48}));
  Rectangle r = icon_rect(h);
  Rectangle box = row.ent().get<UIComponent>().rect();
  CHECK_APPROX(r.width, 30.f); // the button rule: 60% of a 50px height
  CHECK_APPROX(r.height, 30.f);
  CHECK_APPROX(r.x, box.x + 10.f);
  CHECK_APPROX(r.y + r.height / 2, box.y + box.height / 2);
}

TEST(label_icon_clears_the_text) {
  ImmTestHarness h;
  auto tex = compass_texture();
  auto row = label(h.context(), mk(h.root(), 0), "Survey notes",
                   boxed(240, 50)
                       .with_icon(tex, {0, 0, 48, 48})
                       .with_icon_size(ComponentSize{pixels(24), pixels(24)}));
  Rectangle r = icon_rect(h);
  CHECK_APPROX(r.width, 24.f);
  // 10px padding, 24px icon, 8px gap: the label does not paint under it.
  CHECK_APPROX(row.ent().get<HasLabel>().text_x_offset, 42.f);
}

TEST(right_icon_packs_to_the_end) {
  ImmTestHarness h;
  auto tex = compass_texture();
  auto row = div(h.context(), mk(h.root(), 0),
                 boxed(240, 50)
                     .with_icon(tex, {0, 0, 48, 48})
                     .with_icon_position(IconPosition::Right));
  Rectangle r = icon_rect(h);
  Rectangle box = row.ent().get<UIComponent>().rect();
  CHECK_APPROX(r.x + r.width, box.x + box.width - 10.f);
}

TEST(centred_icon_needs_no_hand_tuned_padding) {
  ImmTestHarness h;
  auto tex = compass_texture();
  // The cartographer tab: a 24px icon in a 48px box used to take 15px of
  // left padding worked out by hand.
  auto tab = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(48), pixels(48)})
                     .with_icon(tex, {0, 0, 48, 48})
                     .with_icon_size(ComponentSize{pixels(24), pixels(24)})
                     .with_icon_position(IconPosition::Center));
  Rectangle r = icon_rect(h);
  CHECK(centred_in(r, tab.ent().get<UIComponent>().rect()));

  ImmTestHarness h2;
  auto btn = button(h2.context(), mk(h2.root(), 0),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(48), pixels(48)})
                        .with_icon(tex, {0, 0, 48, 48})
                        .with_icon_size(ComponentSize{pixels(24), pixels(24)})
                        .with_icon_position(IconPosition::Center));
  Rectangle b = icon_rect(h2, "btn_icon");
  CHECK(centred_in(b, btn.ent().get<UIComponent>().rect()));
}

TEST(sprite_carries_an_icon_and_a_vstack_stays_a_column) {
  auto tex = compass_texture();
  {
    ImmTestHarness h;
    sprite(h.context(), mk(h.root(), 0), tex, {0, 0, 48, 48},
           boxed(120, 80)
               .with_icon(tex, {0, 0, 48, 48})
               .with_icon_size(ComponentSize{pixels(20), pixels(20)}));
    CHECK_APPROX(icon_rect(h).width, 20.f);
  }
  {
    ImmTestHarness h3;
    auto sp = sprite(h3.context(), mk(h3.root(), 0), tex, {0, 0, 48, 48},
                     boxed(260, 116)
                         .with_absolute_position(60, 262)
                         .with_icon(tex, {0, 0, 48, 48})
                         .with_icon_size(ComponentSize{pixels(36), pixels(36)})
                         .with_icon_position(IconPosition::Right));
    Rectangle r = icon_rect(h3);
    Rectangle box = sp.ent().get<UIComponent>().rect();
    CHECK_APPROX(r.x + r.width, box.x + box.width - 10.f);
  }

  ImmTestHarness h2;
  auto col = vstack(h2.context(), mk(h2.root(), 0),
                    boxed(200, 160).with_icon(tex, {0, 0, 48, 48}));
  div(h2.context(), mk(col.ent(), 1),
      ComponentConfig{}.with_size(ComponentSize{pixels(80), pixels(30)})
          .with_debug_name("under_icon"));
  h2.layout_only();
  UIComponent *icon = h2.find("icon");
  UIComponent *under = h2.find("under_icon");
  CHECK(icon && under);
  if (icon && under)
    CHECK(under->rect().y >= icon->rect().y + icon->rect().height - 1.f);
}

TEST(no_icon_no_child_and_centre_survives_overrides) {
  ImmTestHarness h;
  div(h.context(), mk(h.root(), 0), boxed(200, 50));
  h.layout_only();
  CHECK(h.find("icon") == nullptr);

  ComponentConfig base{};
  ComponentConfig over{};
  over.with_icon_position(IconPosition::Center)
      .with_flex_direction(FlexDirection::Column);
  ComponentConfig merged = base.apply_overrides(over);
  CHECK(merged.icon_position == IconPosition::Center);
  CHECK(merged.flex_direction_is_explicit);
}

TEST(icon_rows_reach_the_frame) {
  ImmTestHarness h;
  auto tex = compass_texture();
  auto img = raylib::GenImageGradientLinear(160, 90, 0, Color{38, 90, 96, 255},
                                            Color{120, 170, 150, 255});
  auto photo = raylib::LoadTextureFromImage(img);
  raylib::UnloadImage(img);
  h.begin_frame();
  const Color card{246, 242, 228, 255};
  const Color ink{46, 38, 28, 255};
  auto face = [&](ComponentConfig c) {
    return c.with_custom_background(card)
        .with_custom_text_color(ink)
        .with_auto_text_color(false)
        .with_border(Color{190, 175, 140, 255}, pixels(1.f))
        .with_rounded_corners(RoundedCorners().all_round())
        .with_roundness_fraction(0.18f);
  };
  label(h.context(), mk(h.root(), 9), "with_icon on div, label, sprite, button",
        ComponentConfig{}
            .with_size(ComponentSize{pixels(700), pixels(36)})
            .with_absolute_position(60, 28)
            .with_custom_text_color(ink)
            .with_auto_text_color(false)
            .with_font_size(pixels(24.f)));
  // A div that is not a button, with a child of its own after the icon.
  auto row = div(h.context(), mk(h.root(), 0),
                 face(boxed(520, 64)
                          .with_absolute_position(60, 90)
                          .with_icon(tex, {0, 0, 48, 48})
                          .with_icon_size(
                              ComponentSize{pixels(40), pixels(40)})
                          .with_gap(pixels(14.f))));
  label(h.context(), mk(row.ent(), 1), "div   compass rose, 40px icon",
        ComponentConfig{}
            .with_size(ComponentSize{pixels(420), pixels(44)})
            .with_custom_text_color(ink)
            .with_auto_text_color(false)
            .with_font_size(pixels(21.f)));
  label(h.context(), mk(h.root(), 1), "label   text clears the icon",
        face(boxed(520, 64)
                 .with_absolute_position(60, 176)
                 .with_icon(tex, {0, 0, 48, 48})
                 .with_icon_size(ComponentSize{pixels(40), pixels(40)})
                 .with_font_size(pixels(21.f))));
  sprite(h.context(), mk(h.root(), 2), photo, {0, 0, 160, 90},
         boxed(256, 144)
             .with_absolute_position(60, 262)
             .with_icon(tex, {0, 0, 48, 48})
             .with_icon_size(ComponentSize{pixels(36), pixels(36)})
             .with_icon_position(IconPosition::Right));
  label(h.context(), mk(h.root(), 3), "sprite, right icon",
        ComponentConfig{}
            .with_size(ComponentSize{pixels(260), pixels(30)})
            .with_absolute_position(60, 418)
            .with_custom_text_color(ink)
            .with_auto_text_color(false)
            .with_font_size(pixels(19.f)));
  button(h.context(), mk(h.root(), 4),
         face(ComponentConfig{"  button, unchanged"}
                  .with_size(ComponentSize{pixels(280), pixels(64)})
                  .with_padding(Padding::all(pixels(10.f)))
                  .with_absolute_position(360, 262)
                  .with_icon(tex, {0, 0, 48, 48})
                  .with_font_size(pixels(20.f))));
  for (int i = 0; i < 3; i++)
    div(h.context(), mk(h.root(), 10 + i),
        face(ComponentConfig{}
                 .with_size(ComponentSize{pixels(56), pixels(56)})
                 .with_absolute_position(360 + i * 72, 350)
                 .with_icon(tex, {0, 0, 48, 48})
                 .with_icon_size(ComponentSize{pixels(24), pixels(24)})
                 .with_icon_position(IconPosition::Center)));
  label(h.context(), mk(h.root(), 5), "centred tabs, no hand padding",
        ComponentConfig{}
            .with_size(ComponentSize{pixels(340), pixels(30)})
            .with_absolute_position(360, 420)
            .with_custom_text_color(ink)
            .with_auto_text_color(false)
            .with_font_size(pixels(19.f)));

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(Color{226, 216, 192, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto cap = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(cap.has_value());
  if (!cap)
    return;
  auto pixel = [&](int x, int y) {
    const size_t i = (static_cast<size_t>(y) * cap->width + x) * 4;
    return Color{cap->pixels[i], cap->pixels[i + 1], cap->pixels[i + 2],
                 cap->pixels[i + 3]};
  };
  // Icon centres: the div row, the label row and the first centred tab.
  for (auto [x, y] :
       {std::pair{76, 122}, std::pair{76, 208}, std::pair{380, 378}}) {
    Color c = pixel(x, y);
    CHECK(c.r < 130 && c.b < 90); // compass ink, not card
  }
  CHECK(pixel(150, 330).g > 80); // sprite gradient is under its icon
  if (!shot_path.empty()) {
    auto png = capture_render_texture_png(graphics::get_render_texture());
    CHECK(png.has_value());
    std::ofstream out(shot_path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(png->bytes.data()),
              static_cast<std::streamsize>(png->bytes.size()));
  }
}

int main(int argc, char **argv) {
  for (int i = 1; i + 1 < argc; i++)
    if (std::strcmp(argv[i], "--shot") == 0)
      shot_path = argv[i + 1];
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("icon containers");
  graphics::shutdown();
  return result;
}
