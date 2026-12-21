// sokol_color_emoji_test.cpp
// Colour emoji on the real backend: the system face through CoreText, an
// RGBA atlas beside the R8 one, and the same advance in measurement and
// in pixels. Headless Metal, no window. The cluster and atlas rules
// themselves are color_glyph_test, which needs no GPU.
//
// With --png <path> it also writes the scene the checks render, which is
// where the screenshot in the pull request came from: a message, two
// folders that differ only by their emoji, and a field whose caret and
// selection band are placed by measure_text and nothing else.
//
// macOS/Metal only -- registered in tests/Makefile behind Darwin.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) &&    \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#include "ui_test_harness.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace g = afterhours::graphics;
namespace ui = afterhours::ui;
namespace imm = afterhours::ui::imm;
using afterhours::Color;
using afterhours::ui::ComponentSize;
using afterhours::ui::pixels;
using afterhours::ui::imm::ComponentConfig;
using afterhours::ui::imm::mk;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    std::fprintf(stderr, "  FAIL: %s\n", what);
    failures++;
  }
}
static bool near(float a, float b, float within = 0.6f) {
  return std::fabs(a - b) <= within;
}

static constexpr int W = 880;
static constexpr int H = 520;
static afterhours::Font face;

static float width_of(const std::string &s, float size = 32.f) {
  return afterhours::measure_text(face, s.c_str(), size, 1.f).x;
}

static std::vector<std::uint8_t> frame_pixels() {
  const auto captured =
      afterhours::capture_render_texture_rgba(g::metal_detail::g_headless_rt);
  return captured ? captured->pixels : std::vector<std::uint8_t>{};
}

// Pixels with a colour of their own, in a rectangle. An outline glyph
// tinted one colour and a replacement box both fail this in the places
// it is asked, which is the point of asking it.
static int saturated(const std::vector<std::uint8_t> &px, int x0, int y0,
                     int x1, int y1) {
  int count = 0;
  for (int y = std::max(0, y0); y < std::min(H, y1); y++)
    for (int x = std::max(0, x0); x < std::min(W, x1); x++) {
      const std::uint8_t *p = &px[(static_cast<std::size_t>(y) * W + x) * 4];
      const int hi = std::max({p[0], p[1], p[2]});
      const int lo = std::min({p[0], p[1], p[2]});
      if (hi - lo > 60)
        count++;
    }
  return count;
}

static void text(const std::string &s, float x, float y, float size,
                 Color colour) {
  afterhours::draw_text_ex(face, s.c_str(), {x, y}, size, 1.f, colour);
}

static void scene() {
  const Color ink{232, 234, 240, 255};
  const Color muted{150, 156, 170, 255};
  afterhours::draw_rectangle(RectangleType{0, 0, W, H}, Color{24, 26, 33, 255});
  text("Colour emoji in ordinary text", 48, 36, 34, ink);
  text("the system face, an RGBA atlas, one advance for measure and draw",
       48, 82, 19, muted);

  afterhours::draw_rectangle_rounded(RectangleType{48, 132, 640, 92}, 0.14f, 8,
                                     Color{38, 41, 54, 255});
  text("Maya", 72, 148, 18, muted);
  text("ship it 🚀 the build is green ✅ thanks 👨🏽‍💻", 72, 176, 27, ink);

  // The gap's own example: two folders that differ only by their emoji
  // read as the same name when both are a box.
  text("📁 Design — 🇺🇸 launch", 48, 256, 26, ink);
  text("🎨 Design — 🇫🇷 launch", 48, 300, 26, ink);
  text("3️⃣ things left · ❤️‍🔥 · 🏳️‍🌈 · ☃ in text stays text", 48, 344, 26,
       ink);

  // A field: the selection band and the caret come from measure_text of
  // the prefix, which is how the text widgets place theirs.
  const std::string value = "party 🎉 on Friday";
  const float size = 27.f;
  const float field_x = 48.f, field_y = 408.f;
  afterhours::draw_rectangle_rounded(RectangleType{field_x, field_y, 560, 58},
                                     0.2f, 8, Color{16, 18, 24, 255});
  const std::string before = "party ";
  const std::string selected = "party 🎉";
  const float band_x = field_x + 18 + width_of(before, size);
  const float band_w = width_of(selected, size) - width_of(before, size);
  afterhours::draw_rectangle(RectangleType{band_x, field_y + 10, band_w, 38},
                             Color{46, 84, 160, 255});
  text(value, field_x + 18, field_y + 13, size, ink);
  const float caret_x = field_x + 18 + width_of(value, size) + 2;
  afterhours::draw_rectangle(RectangleType{caret_x, field_y + 11, 2, 36},
                             Color{120, 180, 255, 255});
}

int main(int argc, char **argv) {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "colour emoji test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }
  const std::filesystem::path font_path =
      std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
      "AtkinsonHyperlegible-Regular.ttf";
  face = afterhours::load_font_from_file(font_path.c_str());
  check(afterhours::is_font_loaded(face), "outline face loaded");
  check(afterhours::color_glyph::has_provider(),
        "the implementation unit installed the system provider");
  check(!afterhours::font_has_glyph(face, 0x1F600),
        "the outline face really lacks the emoji");

  // Measurement. A cluster is one advance however it was spelled, and it
  // is the colour face's advance rather than a replacement's.
  const float emoji = width_of("😀");
  const float em = afterhours::font_em_px(face.id, 32.f);
  std::printf("  em %.2f of a 32px size, emoji advance %.2f, replacement "
              "%.2f\n",
              static_cast<double>(em), static_cast<double>(emoji),
              static_cast<double>(width_of("☃")));
  check(emoji > em * 0.8f && emoji < em * 1.25f,
        "an emoji advances about an em, not a font size");
  check(near(width_of("👨🏽‍💻"), emoji), "a ZWJ profession is one advance");
  check(near(width_of("🇺🇸"), emoji), "a flag is one advance");
  check(near(width_of("🇺🇸🇫🇷"), 2.f * emoji), "two flags are two");
  check(near(width_of("3️⃣"), emoji), "a keycap is one advance");
  check(near(width_of("a😀b"), width_of("a") + emoji + width_of("b"), 1.2f),
        "runs sum to the string");
  // Caret maths: the prefix widths a text field walks step over the
  // whole cluster and land where the next letter starts.
  check(near(width_of("party 🎉") - width_of("party "), emoji, 1.2f),
        "the caret steps one cluster");
  check(width_of("☃") > 0.f && !near(width_of("☃"), emoji, 0.1f),
        "a text-default snowman keeps the outline path");
  // Large sizes, because the system face's small strikes advance wider
  // than their em (17px at 13) and that is the face to believe, not a
  // number to correct here.
  check(near(width_of("😀", 64.f), emoji * 2.f, 1.5f),
        "the advance scales with the size");
  check(width_of("😀", 16.f) > afterhours::font_em_px(face.id, 16.f),
        "and a small strike keeps its own wider advance");
  // Spacing is the spacing fontstash puts after a glyph.
  check(near(afterhours::measure_text(face, "😀😀", 32.f, 3.f).x,
             2.f * emoji + 4.f, 1.2f),
        "letter spacing applies per cluster");

  // Pixels, untinted: blue art in red text on white. A tinted mask could
  // not produce a blue-dominant pixel here at all.
  g::begin_drawing();
  afterhours::draw_rectangle(RectangleType{0, 0, W, H},
                             Color{255, 255, 255, 255});
  text("x🟦x", 60, 60, 64, Color{220, 0, 0, 255});
  g::end_drawing();
  std::vector<std::uint8_t> px = frame_pixels();
  check(px.size() == static_cast<std::size_t>(W) * H * 4, "frame captured");
  int blue = 0, red = 0;
  const int emoji_x = 60 + static_cast<int>(width_of("x", 64.f));
  for (int y = 40; y < 160; y++)
    for (int x = 0; x < 320; x++) {
      const std::uint8_t *p = &px[(static_cast<std::size_t>(y) * W + x) * 4];
      if (p[2] > 120 && p[2] > p[0] + 60)
        blue++;
      if (p[0] > 150 && p[0] > p[2] + 80)
        red++;
    }
  check(blue > 400, "the blue square drew blue in red text");
  check(red > 50, "the letters drew in the text colour");
  check(saturated(px, emoji_x, 40, emoji_x + 70, 160) > 400,
        "and it drew where measurement said the pen was");

  // A plain label through the UI renderer, which is the path the gap is
  // about: InlineObject only ever reached spans a caller built.
  {
    ui_test::ImmTestHarness h;
    imm::div(h.context(), mk(h.root(), 0),
             ComponentConfig{}
                 .with_size(ComponentSize{pixels(700), pixels(80)})
                 .with_custom_background(Color{30, 32, 42, 255})
                 .with_label("deploy 🚀 done 🎉")
                 .with_font_size(40.f)
                 .with_custom_text_color(Color{235, 235, 235, 255}));
    h.layout_only();
    afterhours::Entity &font_ent =
        afterhours::EntityHelper::createPermanentEntity();
    auto &fm = font_ent.addComponent<ui::FontManager>();
    fm.load_font(ui::UIComponent::DEFAULT_FONT, face);
    g::begin_drawing();
    afterhours::draw_rectangle(RectangleType{0, 0, W, H},
                               Color{30, 32, 42, 255});
    ui::RenderImm<ui_test::TestInputAction> renderer;
    renderer.for_each_with_derived(h.root(), h.context(), fm, 0.f);
    g::end_drawing();
    px = frame_pixels();
    check(saturated(px, 0, 0, 700, 120) > 200,
          "a plain UI label draws its emoji in colour");
  }

  // The scene, twice: the second frame is the atlas serving what the
  // first rasterised, and it must be the same picture.
  g::begin_drawing();
  scene();
  g::end_drawing();
  const std::vector<std::uint8_t> first = frame_pixels();
  const std::size_t cached = afterhours::color_glyph::cached_count();
  g::begin_drawing();
  scene();
  g::end_drawing();
  px = frame_pixels();
  check(first == px, "the second frame is byte-identical");
  check(afterhours::color_glyph::cached_count() == cached,
        "and rasterised nothing new");
  check(saturated(px, 48, 132, 688, 224) > 300, "the message has colour");
  check(saturated(px, 48, 400, 608, 470) > 100, "the field has colour");

  for (int i = 1; i + 1 < argc; i++)
    if (std::string(argv[i]) == "--png")
      check(afterhours::capture_render_texture(
                g::metal_detail::g_headless_rt, argv[i + 1]),
            "screenshot written");

  std::printf("sokol_color_emoji_test: %d/%d\n", checks - failures, checks);
  return failures ? 1 : 0;
}
