// A glyph the atlas refused draws a box (hanabi #353).
//
// Before this it drew nothing and advanced nothing, so the character was
// absent and the rest of the line closed up over the gap -- while measurement,
// which reads font advances, had reserved room for it. The atlas here is 16x16
// with the expanding callback replaced, which is the 4096 cap at a size a test
// can reach: no 32px glyph fits in it at all.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/image.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace g = afterhours::graphics;
using afterhours::Color;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

struct Step {
  FONSquad quad;
  float from;
  float to;
};

static std::vector<Step> walk(FONScontext *ctx, int font, const char *text,
                              float size, float spacing = 0.f,
                              int align = FONS_ALIGN_LEFT | FONS_ALIGN_TOP,
                              float x = 0.f, float y = 0.f) {
  fonsSetFont(ctx, font);
  fonsSetAlign(ctx, align);
  fonsSetSize(ctx, size);
  fonsSetSpacing(ctx, spacing);
  std::vector<Step> out;
  FONStextIter iter;
  FONSquad quad{};
  if (fonsTextIterInit(ctx, &iter, x, y, text, nullptr))
    while (fonsTextIterNext(ctx, &iter, &quad))
      out.push_back({quad, iter.x, iter.nextx});
  return out;
}

static float advance(FONScontext *ctx, int font, const char *text, float size,
                     float spacing = 0.f) {
  fonsSetFont(ctx, font);
  fonsSetAlign(ctx, FONS_ALIGN_LEFT | FONS_ALIGN_TOP);
  fonsSetSize(ctx, size);
  fonsSetSpacing(ctx, spacing);
  return fonsTextAdvance(ctx, text, nullptr);
}

static bool ink(const afterhours::RGBACapture &shot, int x, int y) {
  if (x < 0 || y < 0 || x >= shot.width || y >= shot.height)
    return false;
  return shot.pixels[(static_cast<std::size_t>(y) * shot.width + x) * 4] > 160;
}

int main() {
  g::Config config;
  config.display = g::DisplayMode::Headless;
  config.width = 240;
  config.height = 96;
  config.title = "atlas tofu";
  if (!g::init(config)) {
    std::printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }
  const afterhours::Font font = afterhours::load_font_from_file(
      AFTERHOURS_TEST_FIXTURES "/AtkinsonHyperlegible-Regular.ttf");
  check(font.id != FONS_INVALID, "fixture font loads");
  auto *ctx = g::metal_detail::g_fons_ctx;
  check(ctx != nullptr, "fontstash context exists");
  if (!ctx)
    return 1;

  const char *text = "AVATAR wide 0123";
  const float measured = advance(ctx, font.id, text, 32.f);
  const auto roomy = walk(ctx, font.id, text, 32.f);
  check(!roomy.empty() && roomy.back().to == measured,
        "a roomy atlas draws the width it measures");
  bool any_substitute = false;
  for (const auto &step : roomy)
    any_substitute = any_substitute || step.quad.substitute;
  check(!any_substitute, "and no box stands in for a glyph that fitted");

  check(fonsResetAtlas(ctx, 16, 16) != 0, "atlas resets to nothing");
  int refused = 0;
  fonsSetErrorCallback(
      ctx,
      [](void *p, int error, int) {
        if (error == FONS_ATLAS_FULL)
          ++*static_cast<int *>(p);
      },
      &refused);

  const auto full = walk(ctx, font.id, text, 32.f);
  check(refused > 0, "the atlas really is refusing glyphs");
  check(full.size() == roomy.size(), "every codepoint still yields a step");
  check(!full.empty() && full.back().to == measured,
        "drawn width at the cap is the measured width, gap included");
  int boxes = 0;
  for (const auto &step : full)
    boxes += step.quad.substitute ? 1 : 0;
  std::printf("%d of %zu codepoints drew as boxes\n", boxes, full.size());
  check(boxes == static_cast<int>(full.size()) - 2,
        "every refused letter is a box and the two spaces are not");

  // A space is four transparent pixels and fits an atlas no letter does, so
  // fill what is left with small glyphs before asking about one.
  for (float size = 5.f; size <= 20.f; size += 1.f)
    walk(ctx, font.id, "abcdefghijklmnopqrstuvwxyz", size);
  const auto spaced = walk(ctx, font.id, "A B", 33.f, 5.f);
  check(spaced.size() == 3, "a space is a step");
  if (spaced.size() == 3) {
    check(spaced[1].quad.substitute == 0 &&
              spaced[1].quad.x1 == spaced[1].quad.x0,
          "a refused space has no ink");
    check(spaced[1].to > spaced[1].from, "but it keeps its advance");
    check(spaced.back().to == advance(ctx, font.id, "A B", 33.f, 5.f),
          "spacing and kerning match measurement at the cap");
  }
  check(walk(ctx, font.id, "AV", 32.f).back().to ==
            advance(ctx, font.id, "AV", 32.f),
        "a kerned pair does too");

  const auto right = walk(ctx, font.id, "HI", 32.f, 0.f,
                          FONS_ALIGN_RIGHT | FONS_ALIGN_TOP, 200.f, 0.f);
  check(!right.empty() && right.back().to == 200.f,
        "right alignment lands on its edge instead of the short bounds");

  // Pixels: an outline where the letters should be, hollow in the middle.
  const auto boxes_at = walk(ctx, font.id, "HI", 40.f, 0.f,
                             FONS_ALIGN_LEFT | FONS_ALIGN_TOP, 10.f, 10.f);
  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, 240, 96}, Color{0, 0, 0, 255});
  afterhours::draw_text_ex(font, "HI", Vector2Type{10, 10}, 40.f, 1.f,
                           Color{255, 255, 255, 255});
  g::end_frame();
  const auto shot = afterhours::capture_render_texture_rgba(g::get_render_texture());
  check(shot.has_value() && boxes_at.size() == 2, "the frame reads back");
  if (shot && boxes_at.size() == 2) {
    for (const auto &step : boxes_at) {
      const int x0 = static_cast<int>(step.quad.x0);
      const int x1 = static_cast<int>(step.quad.x1);
      const int y0 = static_cast<int>(step.quad.y0);
      const int y1 = static_cast<int>(step.quad.y1);
      check(ink(*shot, (x0 + x1) / 2, y0) && ink(*shot, (x0 + x1) / 2, y1 - 1) &&
                ink(*shot, x0, (y0 + y1) / 2) && ink(*shot, x1 - 1, (y0 + y1) / 2),
            "the substitute has four sides");
      check(!ink(*shot, (x0 + x1) / 2, (y0 + y1) / 2),
            "and is a box, not a redaction");
    }
    int lit = 0;
    for (std::size_t i = 0; i < shot->pixels.size(); i += 4)
      lit += shot->pixels[i] > 160 ? 1 : 0;
    check(lit > 100, "a refused string is visible at all");
  }

  // The CPU readers, which used to be handed the previous quad unchanged.
  auto image = afterhours::make_image(120, 64, Color{0, 0, 0, 255});
  check(image.has_value() &&
            afterhours::draw_text_ex(*image, font, "HI", Vector2Type{10, 10},
                                     40.f, 1.f, Color{255, 255, 255, 255}),
        "text into a CPU image");
  if (image && boxes_at.size() == 2) {
    const int x = static_cast<int>((boxes_at[0].quad.x0 + boxes_at[0].quad.x1) / 2);
    const int top = static_cast<int>(boxes_at[0].quad.y0);
    const int middle =
        static_cast<int>((boxes_at[0].quad.y0 + boxes_at[0].quad.y1) / 2);
    const auto border = afterhours::try_pixel(*image, x, top);
    const auto centre = afterhours::try_pixel(*image, x, middle);
    check(border && border->r > 160 && centre && centre->r < 40,
          "and it is the same hollow box there");
  }
  const auto alpha = afterhours::glyph_substitute_alpha(20, 28);
  check(alpha.size() == 20 * 28 && alpha[10] == 255 &&
            alpha[14 * 20 + 10] == 0,
        "the shared outline is hollow");
  check(afterhours::glyph_substitute_alpha(0, 28).empty(),
        "and empty at no width");

  check(fonsResetAtlas(ctx, 2048, 2048) != 0, "atlas restores");
  const auto again = walk(ctx, font.id, text, 32.f);
  bool boxes_left = false;
  for (const auto &step : again)
    boxes_left = boxes_left || step.quad.substitute;
  check(!boxes_left && again.back().to == measured,
        "room again means real glyphs again, at the same width");

  g::shutdown();
  std::printf("sokol_atlas_tofu_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}
