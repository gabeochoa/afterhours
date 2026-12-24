#pragma once

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {
struct Ink {
  int top = 10000;
  int bottom = -1;
  int pixels = 0;
  [[nodiscard]] int height() const { return bottom - top + 1; }
};

FontManager make_fonts() {
  FontManager fonts;
  const char *regular = "/System/Library/Fonts/Supplemental/Arial.ttf";
  const char *bold = "/System/Library/Fonts/Supplemental/Arial Bold.ttf";
  if (std::filesystem::exists(regular) && std::filesystem::exists(bold)) {
    fonts.load_font("ui", regular);
    fonts.load_font("ui@bold", bold);
  } else {
    fonts.load_font("ui", get_default_font());
    fonts.load_font("ui@bold", get_default_font());
  }
  fonts.load_font(UIComponent::DEFAULT_FONT, fonts.get_font("ui"));
  fonts.load_font(UIComponent::UNSET_FONT, fonts.get_font("ui"));
  return fonts;
}

ComponentConfig line(float y, const char *font) {
  return ComponentConfig{}
      .with_size({pixels(660), pixels(64)})
      .with_absolute_position(48, y)
      .with_skip_grid_snap(true)
      .with_transparent_bg()
      .with_font(font, pixels(40))
      .with_text_inset(0.f)
      .with_alignment(TextAlignment::Left);
}

struct Shot {
  Ink regular;
  Ink bold;
  Ink whole_bold;
};

// Caps only: a descender in one run would make ink heights incomparable.
Shot render(bool batched) {
  ui_test::ImmTestHarness h;
  h.context().screen_width = 760;
  h.context().screen_height = 440;
  h.begin_frame();
  const Color white{235, 240, 247, 255};
  const Color teal{45, 212, 191, 255};
  div(h.context(), mk(h.root(), 0),
      line(112, "ui")
          .with_styled_label(std::vector<TextSpan>{
              {"HAMBURGE ", white},
              {"BOLDH", teal, colors::FontWeight::Bold},
              {" FONSTIV", white}}));
  div(h.context(), mk(h.root(), 1),
      line(176, "ui@bold")
          .with_label("BOLDH WHOLE LABEL")
          .with_custom_text_color(teal));
  h.layout_only();
  FontManager fonts = make_fonts();
  graphics::begin_frame();
  graphics::clear_background(Color{13, 17, 23, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  Shot shot;
  if (!capture)
    return shot;
  for (int y = 105; y < 250; ++y)
    for (int x = 0; x < capture->width; ++x) {
      const size_t o = (static_cast<size_t>(y) * capture->width + x) * 4;
      const int r = capture->pixels[o], g = capture->pixels[o + 1],
                b = capture->pixels[o + 2];
      Ink *ink = nullptr;
      if (y < 172 && r > 180 && g > 180 && b > 180)
        ink = &shot.regular;
      else if (g > 140 && b > 120 && r < 120)
        ink = y < 172 ? &shot.bold : &shot.whole_bold;
      if (!ink)
        continue;
      ink->top = std::min(ink->top, y);
      ink->bottom = std::max(ink->bottom, y);
      ++ink->pixels;
    }
  return shot;
}
} // namespace

TEST(bold_run_matches_its_neighbours) {
  for (const bool batched : {false, true}) {
    Shot shot = render(batched);
    CHECK(shot.regular.pixels > 200);
    CHECK(shot.bold.pixels > 200);
    CHECK(shot.bold.height() >= shot.regular.height() * 9 / 10);
    CHECK(shot.bold.height() <= shot.regular.height() * 11 / 10 + 2);
    CHECK(std::abs(shot.bold.bottom - shot.regular.bottom) <= 3);
    CHECK(shot.whole_bold.pixels > 200);
    CHECK(std::abs(shot.bold.height() - shot.whole_bold.height()) <= 1);
  }
}
