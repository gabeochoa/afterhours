#pragma once

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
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

ComponentConfig line(float y, std::vector<TextSpan> spans, float size = 40.f) {
  return ComponentConfig{}
      .with_size({pixels(660), pixels(64)})
      .with_absolute_position(48, y)
      .with_skip_grid_snap(true)
      .with_transparent_bg()
      .with_font("ui", pixels(size))
      .with_text_inset(0.f)
      .with_alignment(TextAlignment::Left)
      .with_styled_label(std::move(spans));
}

struct Shot {
  Ink regular;
  Ink bold;
  Ink whole_bold;
  std::vector<unsigned char> pixels;
  int width = 0;
  int height = 0;
};

Shot render(bool batched) {
  ui_test::ImmTestHarness h;
  h.context().screen_width = 760;
  h.context().screen_height = 440;
  h.begin_frame();
  const Color white{235, 240, 247, 255};
  const Color teal{45, 212, 191, 255};
  const Color dim{148, 163, 184, 255};
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(700), pixels(340)})
          .with_absolute_position(30, 32)
          .with_skip_grid_snap(true)
          .with_custom_background(Color{27, 33, 45, 255})
          .with_corner_radius(12.f));
  div(h.context(), mk(h.root(), 1),
      line(58, {TextSpan{"Release notes", white}}, 24));
  div(h.context(), mk(h.root(), 2),
      line(112,
           {TextSpan{"HAMBURGE ", white},
            TextSpan{"BOLDH", teal, colors::FontWeight::Bold},
            TextSpan{" FONSTIV", white}}));
  div(h.context(), mk(h.root(), 5),
      ComponentConfig{}
          .with_size({pixels(660), pixels(64)})
          .with_absolute_position(48, 176)
          .with_skip_grid_snap(true)
          .with_transparent_bg()
          .with_font("ui@bold", pixels(40))
          .with_text_inset(0.f)
          .with_alignment(TextAlignment::Left)
          .with_label("BOLDH WHOLE LABEL")
          .with_custom_text_color(teal));
  div(h.context(), mk(h.root(), 3),
      line(262,
           {TextSpan{"The ", dim},
            TextSpan{"watcher", teal, colors::FontWeight::Bold},
            TextSpan{" now opens one stream.", dim}},
           24));
  div(h.context(), mk(h.root(), 4),
      line(306,
           {TextSpan{"Accepted work ", dim},
            TextSpan{"drains", teal, colors::FontWeight::Bold},
            TextSpan{" on shutdown.", dim}},
           24));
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
  shot.pixels = capture->pixels;
  shot.width = capture->width;
  shot.height = capture->height;
  for (int y = 105; y < 250; ++y)
    for (int x = 0; x < shot.width; ++x) {
      const size_t o = (static_cast<size_t>(y) * shot.width + x) * 4;
      const int r = shot.pixels[o], g = shot.pixels[o + 1],
                b = shot.pixels[o + 2];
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
  std::printf("%s regular %d..%d (%d) bold %d..%d (%d)\n",
              batched ? "batched" : "immediate", shot.regular.top,
              shot.regular.bottom, shot.regular.height(), shot.bold.top,
              shot.bold.bottom, shot.bold.height());
  std::printf("%s whole bold %d..%d (%d)\n", batched ? "batched" : "immediate",
              shot.whole_bold.top, shot.whole_bold.bottom,
              shot.whole_bold.height());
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
#ifdef AFTER_HOURS_USE_RAYLIB
    if (batched) {
      raylib::Image img{shot.pixels.data(), shot.width, shot.height, 1,
                        raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
      CHECK(raylib::ExportImage(img, "/tmp/fh-146.png"));
      CHECK(std::filesystem::exists("/tmp/fh-146.png"));
      img.data = nullptr;
    }
#endif
  }
}

