// sokol_text_rects_test.cpp
// text_rects() against real faces and real pixels (hanabi #51).
//
// The recording backend can't tell one face from another -- its measure
// seam never sees the font -- so the weight half of the claim needs a
// backend that can. Atkinson and Archivo Narrow stand in for a regular
// and a bold here because the repo carries no bold, and they measure
// far enough apart that laying a run out in the wrong one is visible in
// where the next run starts. Headless Metal, in the style of
// sokol_geometry_test; macOS only, registered behind Darwin.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include "ui_test_harness.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace g = afterhours::graphics;
using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static constexpr int W = 520;
static constexpr int H = 260;

int main() {
  printf("=== sokol text rects tests ===\n\n");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "text rects test";
  if (!g::init(cfg)) {
    printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }
  capture::enable();

  const auto fixtures = std::filesystem::path(AFTERHOURS_TEST_FIXTURES);
  Entity &font_entity = EntityHelper::createPermanentEntity();
  auto &fonts = font_entity.addComponent<FontManager>();
  fonts.load_font("face", (fixtures / "AtkinsonHyperlegible-Regular.ttf").c_str());
  fonts.load_font("face@bold", (fixtures / "ArchivoNarrow-Regular.ttf").c_str());
  fonts.load_font(UIComponent::DEFAULT_FONT, fonts.get_font("face"));
  fonts.load_font(UIComponent::UNSET_FONT, fonts.get_font("face"));

  const std::string text = "alpha beta gamma delta epsilon zeta";
  const auto styled = [&] {
    return ComponentConfig{}
        .with_size({pixels(220), pixels(130)})
        .with_absolute_position(30, 30)
        .with_styled_label({
            TextSpan{"alpha ", Color{240, 240, 240, 255},
                     colors::FontWeight::Regular, std::nullopt},
            TextSpan{"beta gamma ", Color{255, 180, 60, 255},
                     colors::FontWeight::Bold, std::nullopt},
            TextSpan{"delta epsilon zeta", Color{140, 210, 255, 255},
                     colors::FontWeight::Regular, std::nullopt},
        })
        .with_font("face", pixels(28))
        .with_alignment(TextAlignment::Left)
        .with_text_inset(10.f, 0.f)
        .with_text_overflow(TextOverflow::Wrap)
        .with_line_height(pixels(40))
        .with_selectable_text()
        .with_transparent_bg()
        .with_skip_grid_snap(true);
  };

  // The faces really do disagree, or nothing below can tell them apart.
  const float bold_word =
      measure_text(fonts.get_font("face@bold"), "beta gamma", 28.f, 1.f).x;
  const float regular_word =
      measure_text(fonts.get_font("face"), "beta gamma", 28.f, 1.f).x;
  printf("  \"beta gamma\": bold face %.1fpx, regular %.1fpx\n", bold_word,
         regular_word);
  check(std::fabs(bold_word - regular_word) > 8.f,
        "the two fixture faces measure differently");

  for (bool batched : {false, true}) {
    const char *path = batched ? "batched" : "immediate";
    ImmTestHarness h;
    h.context().screen_width = W;
    h.context().screen_height = H;
    h.begin_frame();
    auto el = div(h.context(), mk(h.root(), 0), styled());
    Entity &ent = el.ent();
    h.layout_only(false, {W, H}, 1.f);

    const size_t begin = text.find("gamma");
    const auto rects =
        text_rects(ent, begin, begin + 11, fonts, h.context().theme, H);
    const auto bold_rects = text_rects(ent, text.find("beta"), begin + 5,
                                       fonts, h.context().theme, H);
    h.context().set_text_selection(ent.id, begin, begin + 11);

    capture::clear();
    g::begin_drawing();
    draw_rectangle(RectangleType{0, 0, W, H}, Color{0, 0, 0, 255});
    draw_rectangle(RectangleType{0, 0, W, H}, Color{0, 0, 0, 255});
    if (batched) {
      RenderBatched<ui_test::TestInputAction> renderer;
      renderer.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
    } else {
      RenderImm<ui_test::TestInputAction> renderer;
      renderer.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
    }
    g::end_drawing();
    auto shot = capture_render_texture_rgba(g::metal_detail::g_headless_rt);
    check(shot.has_value(), std::string("frame read back (") + path + ")");

    std::vector<capture::DrawnCall> texts, bands;
    for (const auto &call : capture::calls()) {
      if (call.entity_id != ent.id)
        continue;
      if (call.op == "text")
        texts.push_back(call);
      // A zero-roundness rounded rect records itself and the plain
      // rectangle it falls through to, so count the plain one.
      if (call.op == "rectangle" && call.color.r == 70 && call.color.g == 130 && call.color.b == 220)
        bands.push_back(call);
    }
    printf("  %s: %zu rects, %zu bands, runs", path, rects.size(),
           bands.size());
    for (const auto &t : texts)
      printf(" [%s @%.1f,%.1f]", t.text.c_str(), t.rect.x, t.rect.y);
    printf("\n");

    check(rects.size() == 2,
          std::string("the phrase crosses the wrap (") + path + ")");
    check(bands.size() == rects.size(),
          std::string("selection painted a band a line (") + path + ")");
    for (size_t i = 0; i < std::min(rects.size(), bands.size()); ++i)
      check(std::fabs(bands[i].rect.x - rects[i].x) < 0.01f &&
                std::fabs(bands[i].rect.y - rects[i].y) < 0.01f &&
                std::fabs(bands[i].rect.width - rects[i].width) < 0.01f &&
                std::fabs(bands[i].rect.height - rects[i].height) < 0.01f,
            std::string("the painted band is the rect (") + path + ")");

    // The bold run's rect is as wide as the bold face drew it, which the
    // regular face couldn't have produced.
    check(bold_rects.size() == 1,
          std::string("the bold run sits on one line (") + path + ")");
    if (bold_rects.size() == 1) {
      check(std::fabs(bold_rects[0].width - bold_word) < 1.5f,
            std::string("the run measured in its own face (") + path + ")");
      check(std::fabs(bold_rects[0].width - regular_word) > 8.f,
            std::string("and not in the component's (") + path + ")");
    }

    if (!shot || rects.size() != 2)
      continue;
    const auto pixel = [&](int x, int y) {
      const size_t i = (static_cast<size_t>(y) * W + x) * 4;
      return Color{shot->pixels[i], shot->pixels[i + 1], shot->pixels[i + 2],
                   shot->pixels[i + 3]};
    };
    // The top of a line box is band and nothing else, so it says plainly
    // whether the band is where the rect says it is.
    for (const RectangleType &r : rects) {
      const int y = static_cast<int>(r.y) + 2;
      const int mid = static_cast<int>(r.x + r.width * 0.5f);
      const Color inside = pixel(mid, y);
      const Color before = pixel(static_cast<int>(r.x) - 3, y);
      check(inside.b > 50 && inside.b > inside.r + 20,
            std::string("band pixels inside the rect (") + path + ")");
      check(before.b < 25,
            std::string("and none just before it (") + path + ")");
    }
    // Ink inside the band: a rect that landed on empty space would pass
    // every check above and still be useless.
    long ink = 0;
    for (const RectangleType &r : rects)
      for (int y = static_cast<int>(r.y); y < r.y + r.height; ++y)
        for (int x = static_cast<int>(r.x); x < r.x + r.width; ++x) {
          const Color c = pixel(x, y);
          if (c.r > 150 || c.g > 170)
            ++ink;
        }
    printf("  %s: %ld ink pixels inside the rects\n", path, ink);
    check(ink > 200, std::string("the words are inside their rects (") + path + ")");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
