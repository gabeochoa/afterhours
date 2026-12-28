#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>

#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

// CHECK_APPROX allows 1.5px, which would call 0.5 and 1.0 the same roundness.
static bool exact(float a, float b) { return std::fabs(a - b) < 0.01f; }

TEST(pill_fraction_and_pixels_mean_what_they_say) {
  ComponentConfig pill;
  pill.with_pill();
  CHECK(pill.roundness.has_value() && *pill.roundness == 1.f);
  CHECK(!pill.corner_radius.has_value());
  CHECK(pill.has_any_rounded_corners());

  // The friction-log chip: 18px tall. 0.5 is 4.5px corners, a pill is 9.
  const RectangleType chip{0.f, 0.f, 90.f, 18.f};
  CHECK(exact(resolve_roundness(std::nullopt, 0.5f, chip) * 18.f / 2.f, 4.5f));
  CHECK(exact(resolve_roundness(std::nullopt, *pill.roundness, chip) * 18.f /
                   2.f,
               9.f));
  CHECK(exact(resolve_roundness(9.f, 0.f, chip), 1.f));

  ComponentConfig fraction;
  fraction.with_pill().with_roundness_fraction(0.25f);
  CHECK(fraction.roundness.has_value() && *fraction.roundness == 0.25f);
  ComponentConfig px;
  px.with_pill().with_corner_radius(6.f);
  CHECK(!px.roundness.has_value());
  CHECK(px.corner_radius.has_value() && *px.corner_radius == 6.f);

  // A caller's corner mask survives with_pill.
  ComponentConfig masked;
  masked.with_rounded_corners(std::bitset<4>(0b0101)).with_pill();
  CHECK(masked.rounded_corners.has_value() &&
        *masked.rounded_corners == std::bitset<4>(0b0101));
}

TEST(the_deprecated_spelling_still_draws_the_same_pixels) {
  ComponentConfig old;
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
  old.with_roundness(0.5f);
  Theme t = Theme::Builder().with_roundness(0.4f).build();
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
  CHECK(old.roundness.has_value() && *old.roundness == 0.5f);
  CHECK(!old.corner_radius.has_value());
  CHECK(exact(t.roundness, 0.4f));
  CHECK(!t.corner_radius.has_value());
}

TEST(the_toggle_track_is_the_capsule_its_comment_promised) {
  ImmTestHarness h;
  h.begin_frame();
  bool on = true;
  toggle_switch(h.context(), mk(h.root(), 0), on,
                ComponentConfig{"Wi-Fi"}.with_size(
                    ComponentSize{pixels(260.f), pixels(40.f)}));
  h.layout_only();
  UIComponent *track = h.find("toggle_track");
  CHECK(track != nullptr);
  if (track) {
    Entity &e = UICollectionHolder::getEntityForID(track->id).asE();
    CHECK(e.has<HasRoundedCorners>());
    if (e.has<HasRoundedCorners>()) {
      const auto &c = e.get<HasRoundedCorners>();
      // Was 0.5: 7px corners on a 28px track whose knob is a circle.
      CHECK(exact(resolve_roundness(c.radius_px, c.roundness, track->rect()),
                   1.f));
    }
  }
}

TEST(render_roundness_spellings_to_png) {
  ImmTestHarness h;
  h.begin_frame();
  auto screen = div(
      h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(800.f), pixels(600.f)})
          .with_custom_background(Color{16, 19, 26, 255})
          .with_flex_direction(FlexDirection::Column)
          .with_padding(Padding::all(pixels(40.f)))
          .with_gap(pixels(24.f)));
  div(h.context(), mk(screen.ent(), 90),
      ComponentConfig{}
          .with_label("0.5 is not a pill")
          .with_size(ComponentSize{pixels(420.f), pixels(32.f)})
          .with_custom_text_color(Color{238, 242, 250, 255})
          .with_font_size(pixels(26.f)));

  struct Row {
    const char *caption;
    ComponentConfig chip;
    Color fill;
  };
  std::vector<Row> rows;
  rows.push_back({"with_roundness_fraction(0.5)  --  quarter-round",
                  ComponentConfig{}.with_roundness_fraction(0.5f),
                  Color{150, 70, 70, 255}});
  rows.push_back({"with_pill()  --  the capsule",
                  ComponentConfig{}.with_pill(), Color{52, 110, 240, 255}});
  rows.push_back({"with_corner_radius(8)  --  8px at any size",
                  ComponentConfig{}.with_corner_radius(8.f),
                  Color{44, 52, 72, 255}});
  for (int i = 0; i < 3; i++) {
    auto row = div(h.context(), mk(screen.ent(), i),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(700.f), pixels(52.f)})
                       .with_flex_direction(FlexDirection::Row)
                       .with_align_items(AlignItems::Center)
                       .with_gap(pixels(24.f)));
    ComponentConfig chip = rows[i].chip;
    chip.with_label("chip")
        .with_size(ComponentSize{pixels(200.f), pixels(40.f)})
        .with_custom_background(rows[i].fill)
        .with_custom_text_color(Color{240, 244, 252, 255})
        .with_rounded_corners(std::bitset<4>(0b1111))
        .with_alignment(TextAlignment::Center)
        .with_font_size(pixels(16.f));
    div(h.context(), mk(row.ent(), 0), chip);
    div(h.context(), mk(row.ent(), 1),
        ComponentConfig{}
            .with_label(rows[i].caption)
            .with_size(ComponentSize{pixels(450.f), pixels(22.f)})
            .with_custom_text_color(Color{180, 190, 210, 255})
            .with_font_size(pixels(15.f)));
  }
  bool on = true, off = false;
  toggle_switch(h.context(), mk(screen.ent(), 10), on,
                ComponentConfig{"Toggle track, now a capsule"}
                    .with_size(ComponentSize{pixels(420.f), pixels(44.f)})
                    .with_custom_text_color(Color{220, 226, 240, 255}));
  toggle_switch(h.context(), mk(screen.ent(), 11), off,
                ComponentConfig{"Off"}
                    .with_size(ComponentSize{pixels(420.f), pixels(44.f)})
                    .with_custom_text_color(Color{220, 226, 240, 255}));
  h.layout_only();

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{16, 19, 26, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::filesystem::create_directories("/tmp/ah-wm-ui-shots");
  const std::filesystem::path out = "/tmp/ah-wm-ui-shots/wm-roundness.png";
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
  const int result = ui_test::run_registered_tests("roundness spelling");
  graphics::shutdown();
  return result;
}
