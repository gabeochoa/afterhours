// Hanabi gap #629: with_soft_shadow was three to eight flat rectangles whose
// number meant total spread, so a shadow token could not be passed through
// it and blur 70 arrived in bands several pixels wide.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <cmath>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {
struct Frame {
  std::optional<RGBACapture> shot;
  std::vector<capture::DrawnCall> calls;
  Color pixel(int x, int y) const {
    const size_t i =
        (static_cast<size_t>(y) * shot->width + static_cast<size_t>(x)) * 4;
    return Color{shot->pixels[i], shot->pixels[i + 1], shot->pixels[i + 2],
                 shot->pixels[i + 3]};
  }
};
Frame render(ui_test::ImmTestHarness &h, bool batched) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  capture::enable();
  capture::clear();
  graphics::begin_frame();
  graphics::clear_background(Color{255, 255, 255, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  Frame f{capture_render_texture_rgba(graphics::get_render_texture()),
          capture::calls()};
  capture::disable();
  CHECK(f.shot.has_value());
  return f;
}
int ops(const Frame &f, const std::string &op) {
  int n = 0;
  for (const auto &c : f.calls)
    n += c.op == op ? 1 : 0;
  return n;
}
ComponentConfig card() {
  return ComponentConfig{}
      .with_size({pixels(180), pixels(110)})
      .with_absolute_position(100, 80)
      .with_skip_grid_snap(true)
      .with_custom_background(Color{255, 255, 255, 255})
      .with_corner_radius(13.f)
      .with_gaussian_shadow(0, 4, 22, Color{0, 0, 0, 200});
}
} // namespace

TEST(the_number_is_the_token) {
  const Shadow s = Shadow::gaussian(0, 4, 11, Color{0, 0, 0, 82});
  CHECK(s.sigma() == 5.5f); // CSS box-shadow: sigma is half the radius
  CHECK(s.spread_px() == 0.f);
  CHECK(Shadow::gaussian_sigma(0, 4, 11, Color{0, 0, 0, 82}, 2).sigma() ==
        11.f);
  CHECK(Shadow::soft(0, 4, 11).layered_spread == 11.f);
  // A positional aggregate keeps its legacy meaning.
  const Shadow legacy{ShadowStyle::Soft, 4, 6, 12, Color{0, 0, 0, 60}};
  CHECK(legacy.layered_spread == 12.f && legacy.sigma() == 0.f);
}

TEST(the_mask_is_a_gaussian) {
  const auto mask = shadow_raster::rasterise_mask(shadow_raster::MaskSpec{
      200, 200, 0, 0, 10.f, 0.f, 1.f});
  CHECK(mask.has_value());
  if (!mask) return;
  const int mid = mask->height / 2;
  const auto alpha = [&](int x) {
    return static_cast<int>(mask->alpha[static_cast<size_t>(mid) * mask->width + x]);
  };
  // Against the error function, not a screenshot: distance outside the edge
  // at the texel centre, allowing for three box blurs and one texel of
  // coverage.
  for (double d : {-20.0, -10.0, 0.0, 10.0, 20.0}) {
    const int x = static_cast<int>(std::lround(mask->pad - d - 0.5));
    const double outside = -(x + 0.5 - mask->pad);
    const double want =
        255.0 * 0.5 * std::erfc(outside / (10.0 * std::sqrt(2.0)));
    CHECK(std::abs(alpha(x) - want) <= 8.0);
  }
  int previous = -1;
  for (int x = 0; x < mask->pad + 40; ++x) {
    CHECK(alpha(x) >= previous); // monotonic: no bands
    previous = alpha(x);
  }
  CHECK(alpha(0) == 0);
  CHECK(alpha(mask->width / 2) == 255);
  // Spread moves the edge by the spread, and negative spread shrinks it.
  const auto spread = shadow_raster::rasterise_mask(shadow_raster::MaskSpec{
      200, 200, 0, 0, 10.f, 6.f, 1.f});
  const auto shrunk = shadow_raster::rasterise_mask(shadow_raster::MaskSpec{
      200, 200, 0, 0, 10.f, -6.f, 1.f});
  CHECK(spread && shrunk);
  if (spread && shrunk) {
    CHECK(std::abs(spread->relative_dest.x - (mask->relative_dest.x - 6)) < 0.01f);
    CHECK(shrunk->width < mask->width);
  }
  CHECK(!shadow_raster::rasterise_mask(
             shadow_raster::MaskSpec{40, 40, 0, 0, 5.f, -30.f, 1.f})
             .has_value());
  // A sharp corner stays sharp, a rounded one does not.
  const auto rounded = shadow_raster::rasterise_mask(shadow_raster::MaskSpec{
      200, 200, 40, 0b1111, 0.5f, 0.f, 1.f});
  CHECK(rounded && rounded->alpha[static_cast<size_t>(rounded->pad + 2) *
                                      rounded->width + rounded->pad + 2] < 40);
}

TEST(the_cache_keys_on_the_shape) {
  shadow_raster::clear_cache();
  shadow_raster::MaskSpec spec{180, 110, 13, 0b1111, 5.5f, 0.f, 1.f};
  const auto first = shadow_raster::raster_for(spec);
  CHECK(first && first->has_texture);
  // Colour and offset are not in the spec at all, which is the point.
  CHECK(shadow_raster::raster_for(spec).has_value());
  CHECK(shadow_raster::cache_stats().hits == 1);
  CHECK(shadow_raster::cache_stats().misses == 1);
  spec.sigma = 11.f;
  CHECK(shadow_raster::raster_for(spec).has_value());
  spec.spread = 2.f;
  CHECK(shadow_raster::raster_for(spec).has_value());
  spec.width = 200;
  CHECK(shadow_raster::raster_for(spec).has_value());
  CHECK(shadow_raster::cache_stats().misses == 4);
  CHECK(shadow_raster::cache_stats().entries == 4);
}

namespace {
void shadow_pixels(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0), card());
  Frame f = render(h, batched);
  if (!f.shot) return;
  CHECK(ops(f, "shadow_gaussian") == 1); // one quad, not eight rectangles
  // Below the card the falloff is gradual and monotonic, where layers step.
  int previous = -1;
  int distinct = 0;
  for (int y = 194; y < 240; ++y) {
    const int v = f.pixel(190, y).r;
    CHECK(v >= previous);
    distinct += v != previous ? 1 : 0;
    previous = v;
  }
  CHECK(distinct > 12);
  CHECK(f.pixel(190, 196).r < 190);
  CHECK(f.pixel(190, 260).r > 245);
  CHECK(f.pixel(190, 130).r == 255); // the card itself
}
} // namespace
TEST(gaussian_pixels_immediate) { shadow_pixels(false); }
TEST(gaussian_pixels_batched) { shadow_pixels(true); }

TEST(a_card_that_clips_its_children_keeps_its_shadow) {
  for (bool batched : {false, true}) {
    ui_test::ImmTestHarness h;
    h.begin_frame();
    auto c = div(h.context(), mk(h.root(), 0),
                 card().with_overflow(Overflow::Hidden));
    div(h.context(), mk(c.ent(), 0),
        ComponentConfig{}
            .with_size({pixels(400), pixels(300)})
            .with_absolute_position(0, 0)
            .with_custom_background(Color{255, 0, 0, 255}));
    Frame f = render(h, batched);
    if (!f.shot) continue;
    CHECK(f.pixel(190, 200).r < 230); // shadow, outside its own clip
    CHECK(f.pixel(320, 200).r == 255); // the child, clipped
    CHECK(f.pixel(190, 130).r > 200 && f.pixel(190, 130).g < 60);
  }
  // An ancestor clip still applies.
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto pane = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size({pixels(200), pixels(130)})
                      .with_absolute_position(90, 70)
                      .with_skip_grid_snap(true)
                      .with_transparent_bg()
                      .with_overflow(Overflow::Hidden));
  div(h.context(), mk(pane.ent(), 0),
      card().with_absolute_position(10, 10));
  Frame f = render(h, true);
  if (f.shot)
    CHECK(f.pixel(190, 215).r == 255);
}

TEST(shadow_only_and_the_layered_shadow_unchanged) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto only = div(h.context(), mk(h.root(), 0), card());
  only.ent().removeComponentIfExists<HasColor>();
  Frame f = render(h, true);
  CHECK(ops(f, "shadow_gaussian") == 1);

  ui_test::ImmTestHarness g;
  g.begin_frame();
  div(g.context(), mk(g.root(), 0),
      ComponentConfig{}
          .with_size({pixels(180), pixels(110)})
          .with_absolute_position(100, 80)
          .with_custom_background(Color{255, 255, 255, 255})
          .with_soft_shadow(0, 4, 16, Color{0, 0, 0, 160}));
  Frame layered = render(g, true);
  CHECK(ops(layered, "shadow_gaussian") == 0);
  CHECK(ops(layered, "rectangle_rounded") >= 8); // its layers, as before
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 460;
  config.height = 320;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("gaussian shadow");
  shadow_raster::clear_cache();
  graphics::shutdown();
  return result;
}
