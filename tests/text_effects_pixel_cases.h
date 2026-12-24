// Pixel cases for display-type text effects, shared by the raylib and
// sokol suites so the two backends are held to the same picture.
//
// text_effects_test covers measurement and layer placement on the
// recording backend, which can't show that a blur spread anything or that
// a gradient changed colour inside a letter. This renders real labels
// through both UI renderers and reads the frame back. Assertions are on
// ink bounds and mean colours rather than exact pixels, because the two
// backends rasterise glyphs differently and neither is the reference for
// the other.
#pragma once

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace text_effect_pixels {

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

inline Font fixture_font() {
  static Font font = [] {
    const auto path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
                      "AtkinsonHyperlegible-Regular.ttf";
    return load_font_from_file(path.c_str(), 128);
  }();
  return font;
}

struct Frame {
  std::optional<RGBACapture> capture;
  Color pixel(int x, int y) const {
    const size_t i =
        (static_cast<size_t>(y) * capture->width + static_cast<size_t>(x)) * 4;
    return Color{capture->pixels[i], capture->pixels[i + 1],
                 capture->pixels[i + 2], capture->pixels[i + 3]};
  }
};

inline ComponentConfig label_box(const std::string &text, float font_size,
                                 TextEffects effects = {},
                                 Color color = Color{255, 255, 255, 255}) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(680), pixels(240)})
      .with_absolute_position(60, 60)
      .with_corner_radius(0)
      .with_skip_grid_snap(true)
      .with_transparent_bg()
      .with_label(text)
      .with_font(UIComponent::DEFAULT_FONT, pixels(font_size))
      .with_alignment(TextAlignment::Left)
      .with_custom_text_color(color)
      .with_text_effects(effects);
}

inline Frame render_label(bool batched, ComponentConfig config) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0), config);
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, fixture_font());
  fonts.load_font(UIComponent::UNSET_FONT, fixture_font());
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
  Frame frame;
  frame.capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(frame.capture.has_value());
  return frame;
}

struct Ink {
  int left = 1 << 20, top = 1 << 20, right = -1, bottom = -1;
  int count = 0;
  double r = 0, g = 0, b = 0;
  int peak = 0;
  int width() const { return right - left + 1; }
  int height() const { return bottom - top + 1; }
  double mean_r() const { return count ? r / count : 0; }
  double mean_g() const { return count ? g / count : 0; }
  double mean_b() const { return count ? b / count : 0; }
};

// Every pixel a predicate accepts, optionally inside a region.
template <typename Pred>
Ink find(const Frame &frame, Pred pred, int x0 = 0, int y0 = 0, int x1 = 1 << 20,
         int y1 = 1 << 20) {
  Ink ink;
  if (!frame.capture)
    return ink;
  x1 = std::min(x1, frame.capture->width);
  y1 = std::min(y1, frame.capture->height);
  for (int y = std::max(0, y0); y < y1; ++y)
    for (int x = std::max(0, x0); x < x1; ++x) {
      const Color c = frame.pixel(x, y);
      if (!pred(c))
        continue;
      ink.left = std::min(ink.left, x);
      ink.top = std::min(ink.top, y);
      ink.right = std::max(ink.right, x);
      ink.bottom = std::max(ink.bottom, y);
      ink.count++;
      ink.r += c.r;
      ink.g += c.g;
      ink.b += c.b;
      ink.peak = std::max({ink.peak, int(c.r), int(c.g), int(c.b)});
    }
  return ink;
}

inline Ink lit(const Frame &frame, int threshold = 24) {
  return find(frame, [threshold](Color c) {
    return std::max({int(c.r), int(c.g), int(c.b)}) > threshold;
  });
}

inline void check_squeeze(bool batched) {
  const Ink plain = lit(render_label(batched, label_box("MMMM", 90.f)));
  const Ink tight = lit(render_label(
      batched, label_box("MMMM", 90.f,
                         TextEffects{}.with_horizontal_scale(0.5f))));
  const Ink wide = lit(render_label(
      batched, label_box("MMMM", 90.f,
                         TextEffects{}.with_horizontal_scale(1.4f))));
  fprintf(stderr, "        ink plain %dx%d, half %dx%d, wide %d\n",
          plain.width(), plain.height(), tight.width(), tight.height(),
          wide.width());
  CHECK(plain.count > 500);
  // The glyphs themselves are narrower, not just closer together, and the
  // height is untouched.
  CHECK(std::abs(tight.width() - plain.width() * 0.5f) < plain.width() * 0.08f);
  CHECK(std::abs(tight.height() - plain.height()) <= 2);
  CHECK(tight.left <= plain.left && tight.left > plain.left - 10);
  CHECK(wide.width() > plain.width() * 1.25f);
}

inline void check_gradient(bool batched) {
  const TextEffects red_blue = TextEffects{}.with_gradient(
      Color{255, 0, 0, 255}, Color{0, 0, 255, 255});
  // One letter, so a per-glyph colour would come out flat and fail.
  Frame frame = render_label(batched, label_box("M", 180.f, red_blue));
  const Ink all = lit(frame);
  CHECK(all.count > 500);
  const int third = std::max(1, all.width() / 3);
  const auto ink = [](Color c) { return int(c.r) + c.b > 40; };
  const Ink left = find(frame, ink, all.left, 0, all.left + third);
  const Ink middle =
      find(frame, ink, all.left + third, 0, all.right - third + 1);
  const Ink right = find(frame, ink, all.right - third + 1, 0);
  fprintf(stderr, "        gradient left r%.0f b%.0f, mid r%.0f b%.0f, "
                  "right r%.0f b%.0f\n",
          left.mean_r(), left.mean_b(), middle.mean_r(), middle.mean_b(),
          right.mean_r(), right.mean_b());
  CHECK(left.count > 50 && right.count > 50);
  CHECK(left.mean_r() > left.mean_b() + 60);
  CHECK(right.mean_b() > right.mean_r() + 60);
  CHECK(middle.mean_r() > 30 && middle.mean_b() > 30);
  CHECK(all.mean_g() < 12); // the label's own white didn't paint over it

  Frame down = render_label(
      batched, label_box("M", 180.f,
                         TextEffects{}.with_gradient(Color{255, 0, 0, 255},
                                                      Color{0, 0, 255, 255},
                                                      false)));
  const Ink tall = lit(down);
  const int band = std::max(1, tall.height() / 3);
  const Ink top = find(down, ink, 0, tall.top, 1 << 20, tall.top + band);
  const Ink bottom = find(down, ink, 0, tall.bottom - band + 1);
  CHECK(top.mean_r() > top.mean_b() + 40);
  CHECK(bottom.mean_b() > bottom.mean_r() + 40);
}

inline void check_blur(bool batched) {
  const Color invisible{0, 0, 0, 0};
  Frame hard = render_label(
      batched, label_box("I", 110.f,
                         TextEffects{}.with_shadow(TextShadow::with_color(
                             Color{255, 0, 0, 255}, 0.f, 0.f)),
                         invisible));
  Frame soft = render_label(
      batched, label_box("I", 110.f,
                         TextEffects{}.with_shadow(TextShadow::blurred(
                             Color{255, 0, 0, 255}, 9.f)),
                         invisible));
  const Ink sharp = find(hard, [](Color c) { return c.r > 3; });
  const Ink blurred = find(soft, [](Color c) { return c.r > 3; });
  fprintf(stderr, "        shadow hard %dx%d peak %d, blurred %dx%d peak %d\n",
          sharp.width(), sharp.height(), sharp.peak, blurred.width(),
          blurred.height(), blurred.peak);
  CHECK(sharp.count > 200);
  // Spread on both axes and a lower peak: a fainter copy, which is what
  // soft used to mean, would keep the hard bounds exactly.
  CHECK(blurred.width() > sharp.width() + 16);
  CHECK(blurred.height() > sharp.height() + 16);
  CHECK(blurred.left < sharp.left - 6 && blurred.right > sharp.right + 6);
  CHECK(blurred.peak < sharp.peak);
  CHECK(blurred.count > sharp.count);
}

inline void check_chromatic_and_stroke(bool batched) {
  const Color invisible{0, 0, 0, 0};
  Frame frame = render_label(
      batched, label_box("MMMM", 90.f,
                         TextEffects{}.with_chromatic(Color{0, 230, 255, 255},
                                                       Color{255, 40, 90, 255},
                                                       12.f),
                         invisible));
  // Where the copies overlap the colours mix, so each pair member is found
  // by the channel only it contributes much of.
  const Ink cyan = find(frame, [](Color c) { return c.g > 60 && c.r < 90; });
  const Ink red = find(frame, [](Color c) { return c.r > 90 && c.g < 90; });
  fprintf(stderr, "        chromatic cyan %d..%d, red %d..%d\n", cyan.left,
          cyan.right, red.left, red.right);
  CHECK(cyan.count > 100 && red.count > 100);
  CHECK(cyan.left < red.left - 12);
  CHECK(red.right > cyan.right + 12);

  // A stroke under a squeeze is squeezed with the letters, and still
  // dilates past them.
  ComponentConfig stroked =
      label_box("MMMM", 90.f, TextEffects{}.with_horizontal_scale(0.6f),
                invisible);
  stroked.with_text_stroke(Color{255, 0, 0, 255}, 5.f);
  const Ink outline = find(render_label(batched, stroked),
                           [](Color c) { return c.r > 24; });
  const Ink squeezed = lit(render_label(
      batched, label_box("MMMM", 90.f,
                         TextEffects{}.with_horizontal_scale(0.6f))));
  CHECK(outline.width() > squeezed.width() + 3);
  CHECK(outline.height() > squeezed.height() + 6);
}

inline void check_repeat_render(bool batched) {
  const TextEffects effects =
      TextEffects{}
          .with_horizontal_scale(0.84f)
          .with_shadow(TextShadow::blurred(Color{30, 40, 160, 220}, 7.f, 3.f, 3.f))
          .with_chromatic(Color{0, 230, 255, 160}, Color{255, 40, 90, 160}, 3.f)
          .with_gradient(Color{255, 210, 90, 255}, Color{170, 50, 210, 255});
  const Ink first = lit(render_label(batched, label_box("FLIGHT", 110.f, effects)));
  const Ink again = lit(render_label(batched, label_box("FLIGHT", 110.f, effects)));
  // The cached raster paints the same picture, and a full stack of layers
  // still leaves the word where one layer would.
  CHECK(first.count > 1000);
  CHECK(first.left == again.left && first.right == again.right &&
        first.top == again.top && first.bottom == again.bottom);
  CHECK(first.count == again.count);
}

inline void check_renderer_agreement() {
  const TextEffects effects =
      TextEffects{}
          .with_horizontal_scale(0.84f)
          .with_shadow(TextShadow::blurred(Color{30, 40, 160, 220}, 7.f, 3.f, 3.f))
          .with_gradient(Color{255, 210, 90, 255}, Color{170, 50, 210, 255});
  for (TextAlignment align :
       {TextAlignment::Left, TextAlignment::Center, TextAlignment::Right}) {
    ComponentConfig config = label_box("FLIGHT", 110.f, effects);
    config.with_alignment(align);
    const Ink imm = lit(render_label(false, config));
    const Ink bat = lit(render_label(true, config));
    fprintf(stderr, "        align %d imm %d..%d batched %d..%d\n",
            int(align), imm.left, imm.right, bat.left, bat.right);
    CHECK(std::abs(imm.left - bat.left) <= 1);
    CHECK(std::abs(imm.right - bat.right) <= 1);
    CHECK(std::abs(imm.top - bat.top) <= 1);
    CHECK(std::abs(imm.bottom - bat.bottom) <= 1);
  }
}

// Hanabi #672: 124 distinct blurred lines in one drawn frame exhausted
// sokol's pools, because lines and bytes were budgeted and handles were
// not. The same frame now spends at most the allowance and the rest of
// the labels draw plain, still there.
inline void check_handle_allowance() {
  text_effect::clear_cache();
  text_stroke::clear_cache();
  const size_t original = text_raster::handle_stats().allowance;
  CHECK(text_raster::handle_stats().live == 0);
  const Font font = fixture_font();
  const TextEffects halo = TextEffects{}.with_shadow(
      TextShadow::blurred(Color{255, 60, 60, 255}, 3.f, 2.f, 2.f));

  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  for (int i = 0; i < 124; ++i) {
    const float x = 10.f + static_cast<float>(i % 8) * 98.f;
    const float y = 8.f + static_cast<float>(i / 8) * 36.f;
    text_effect::draw_layers(font, "row " + std::to_string(i), {x, y}, 18.f,
                             0.f, Color{255, 255, 255, 255}, std::nullopt,
                             halo);
  }
  graphics::end_frame();
  Frame frame;
  frame.capture =
      capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(frame.capture.has_value());
  const auto stats = text_raster::handle_stats();
  fprintf(stderr,
          "        124 blurred lines: allowance %zu live %zu retired %zu "
          "refused %zu\n",
          stats.allowance, stats.live, stats.retired, stats.refused);
  CHECK(stats.live + stats.retired <= stats.allowance);
  CHECK(stats.refused > 0);
  // The last label is past the allowance and still painted, plain.
  const Ink last = find(
      frame, [](Color c) { return c.r > 180 && c.g > 180; }, 300, 540, 420,
      600);
  CHECK(last.count > 20);

  // Retired handles are spent until the next pass, then they are not.
  text_effect::clear_cache();
  CHECK(text_raster::handle_stats().live == 0);

  // The stroke cache drains beside effects, and shares the allowance.
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  for (int i = 0; i < 40; ++i)
    text_stroke::draw(font, "stroke " + std::to_string(i),
                      {10.f, 10.f + static_cast<float>(i % 10) * 30.f}, 18.f,
                      0.f, 2.f, Color{255, 0, 0, 255}, 0.f, 0.f, 0.f);
  graphics::end_frame();
  CHECK(text_raster::handle_stats().retired > 0);
  text_effect::begin_frame();
  CHECK(text_raster::handle_stats().retired == 0);
  text_stroke::clear_cache();
  CHECK(text_raster::handle_stats().live == 0);

  // One allowance between them: effects can spend what a stroke wanted.
  text_raster::set_handle_allowance(4);
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  text_effect::draw_layers(font, "one", {10.f, 10.f}, 18.f, 0.f,
                           Color{255, 255, 255, 255}, std::nullopt, halo);
  text_effect::draw_layers(font, "two", {10.f, 50.f}, 18.f, 0.f,
                           Color{255, 255, 255, 255}, std::nullopt, halo);
  const size_t refused_before = text_raster::handle_stats().refused;
  text_stroke::draw(font, "three", {10.f, 90.f}, 18.f, 0.f, 2.f,
                    Color{255, 0, 0, 255}, 0.f, 0.f, 0.f);
  graphics::end_frame();
  CHECK(text_raster::handle_stats().live == 4);
  CHECK(text_raster::handle_stats().refused > refused_before);
  text_effect::clear_cache();
  text_stroke::clear_cache();
  text_raster::set_handle_allowance(original);
}

} // namespace text_effect_pixels

TEST(imm_squeeze_pixels) { text_effect_pixels::check_squeeze(false); }
TEST(batched_squeeze_pixels) { text_effect_pixels::check_squeeze(true); }
TEST(imm_gradient_pixels) { text_effect_pixels::check_gradient(false); }
TEST(batched_gradient_pixels) { text_effect_pixels::check_gradient(true); }
TEST(imm_blur_pixels) { text_effect_pixels::check_blur(false); }
TEST(batched_blur_pixels) { text_effect_pixels::check_blur(true); }
TEST(imm_chromatic_pixels) {
  text_effect_pixels::check_chromatic_and_stroke(false);
}
TEST(batched_chromatic_pixels) {
  text_effect_pixels::check_chromatic_and_stroke(true);
}
TEST(imm_repeat_render_pixels) {
  text_effect_pixels::check_repeat_render(false);
}
TEST(batched_repeat_render_pixels) {
  text_effect_pixels::check_repeat_render(true);
}

TEST(renderers_place_effected_text_together) {
  text_effect_pixels::check_renderer_agreement();
}

TEST(text_raster_handle_allowance) {
  text_effect_pixels::check_handle_allowance();
}
