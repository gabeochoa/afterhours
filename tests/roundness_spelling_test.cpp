#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>


using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

static bool exact(float a, float b) { return std::fabs(a - b) < 0.01f; }

TEST(pill_fraction_and_pixels_mean_what_they_say) {
  ComponentConfig pill;
  pill.with_pill();
  CHECK(pill.roundness.has_value() && *pill.roundness == 1.f);
  CHECK(!pill.corner_radius.has_value());
  CHECK(pill.has_any_rounded_corners());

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
      CHECK(exact(resolve_roundness(c.radius_px, c.roundness, track->rect()),
                   1.f));
    }
  }
}

TEST(pill_cuts_more_corner_than_half_fraction) {
  ImmTestHarness h;
  h.begin_frame();
  auto chip = [&](int i, float y, ComponentConfig cfg, Color fill) {
    div(h.context(), mk(h.root(), i),
        cfg.with_size(ComponentSize{pixels(200.f), pixels(40.f)})
            .with_absolute_position(40.f, y)
            .with_custom_background(fill)
            .with_rounded_corners(std::bitset<4>(0b1111)));
  };
  chip(0, 40.f, ComponentConfig{}.with_roundness_fraction(0.5f),
       Color{240, 40, 40, 255});
  chip(1, 120.f, ComponentConfig{}.with_pill(), Color{40, 40, 240, 255});
  h.layout_only();
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture) return;
  int red = 0, blue = 0;
  for (size_t i = 0; i + 2 < capture->pixels.size(); i += 4) {
    red += capture->pixels[i] > 200;
    blue += capture->pixels[i + 2] > 200;
  }
  CHECK(red > 6000 && blue > 6000);
  CHECK(blue < red - 100);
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
