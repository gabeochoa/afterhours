// PreparedText against real faces and real pixels.
//
// The recording suite proves a stored layout names the runs the
// renderers drew. This one proves the stronger thing a transcript
// actually relies on: drawing the stored copy puts the same glyphs in
// the same places as drawing the widget, in both renderers, with two
// faces that measure differently enough to notice a wrong one. It also
// sizes real bubbles from laid_out_size() and checks the ink stays
// inside them, which is hanabi #68's 3px drift as a test.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/capture_async.h>
#include <afterhours/src/graphics.h>

#include "ui_test_harness.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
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

static constexpr int W = 960;
static constexpr int H = 640;
static const Color kBg{24, 26, 32, 255};

static std::optional<RGBACapture> frame(const std::function<void()> &draw) {
  g::begin_drawing();
  draw_rectangle(RectangleType{0, 0, W, H}, kBg);
  draw_rectangle(RectangleType{0, 0, W, H}, kBg);
  draw();
  g::end_drawing();
  return capture_render_texture_rgba(g::metal_detail::g_headless_rt);
}

static Color pixel(const RGBACapture &c, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return Color{c.pixels[i], c.pixels[i + 1], c.pixels[i + 2],
               c.pixels[i + 3]};
}

// Pixels that differ at all, and the worst channel difference. Exact is
// the right bar here: both paths hand the same glyph calls to the same
// backend, so a pixel of drift means the stored layout moved something.
static std::pair<long, int> differences(const RGBACapture &a,
                                        const RGBACapture &b,
                                        RectangleType region) {
  long count = 0;
  int worst = 0;
  for (int y = static_cast<int>(region.y); y < region.y + region.height; y++)
    for (int x = static_cast<int>(region.x); x < region.x + region.width;
         x++) {
      const Color p = pixel(a, x, y), q = pixel(b, x, y);
      const int d = std::max({std::abs(p.r - q.r), std::abs(p.g - q.g),
                              std::abs(p.b - q.b)});
      count += d > 0;
      worst = std::max(worst, d);
    }
  return {count, worst};
}

int main() {
  printf("=== sokol prepared text tests ===\n\n");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "prepared text test";
  if (!g::init(cfg)) {
    printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }
  const auto fixtures = std::filesystem::path(AFTERHOURS_TEST_FIXTURES);
  Entity &font_entity = EntityHelper::createPermanentEntity();
  auto &fonts = font_entity.addComponent<FontManager>();
  fonts.load_font("face", (fixtures / "AtkinsonHyperlegible-Regular.ttf").c_str());
  fonts.load_font("face@bold", (fixtures / "ArchivoNarrow-Regular.ttf").c_str());
  fonts.load_font(UIComponent::DEFAULT_FONT, fonts.get_font("face"));
  fonts.load_font(UIComponent::UNSET_FONT, fonts.get_font("face"));
  fonts.set_active("face");

  const auto spans = [] {
    return std::vector<TextSpan>{
        TextSpan{"alpha ", Color{240, 240, 240, 255},
                 colors::FontWeight::Regular, std::nullopt},
        TextSpan{"beta gamma ", Color{255, 180, 60, 255},
                 colors::FontWeight::Bold, std::nullopt},
        TextSpan{"delta epsilon zeta", Color{140, 210, 255, 255},
                 colors::FontWeight::Regular, std::nullopt}};
  };
  const auto widget = [&] {
    return ComponentConfig{}
        .with_size({pixels(260), pixels(150)})
        .with_absolute_position(40, 40)
        .with_styled_label(spans())
        .with_font("face", pixels(28))
        .with_alignment(TextAlignment::Left)
        .with_text_inset(10.f, 0.f)
        .with_text_overflow(TextOverflow::Wrap)
        .with_line_height(pixels(40))
        .with_transparent_bg()
        .with_skip_grid_snap(true);
  };

  for (bool batched : {false, true}) {
    const char *path = batched ? "batched" : "immediate";
    ImmTestHarness h;
    h.context().screen_width = W;
    h.context().screen_height = H;
    h.begin_frame();
    auto el = div(h.context(), mk(h.root(), 0), widget());
    Entity &ent = el.ent();
    h.layout_only(false, {W, H}, 1.f);
    const auto prepared = prepare_label(ent, fonts, h.context().theme, H);
    check(prepared.has_value(), std::string("the label prepared (") + path + ")");
    if (!prepared)
      continue;
    const RectangleType region{30, 30, 300, 180};
    const auto live = frame([&] {
      if (batched)
        RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
            h.root(), h.context(), fonts, 0.f);
      else
        RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
            h.root(), h.context(), fonts, 0.f);
    });
    // The widget is done with; the copy has to stand on its own.
    const PreparedText kept = *prepared;
    const auto stored = frame([&] {
      if (!batched) {
        draw_prepared_text(fonts, kept, {kept.box.x, kept.box.y});
        return;
      }
      Arena arena(Arena::DEFAULT_CAPACITY);
      RenderCommandBuffer buffer(arena);
      collect_prepared_text(buffer, kept, {kept.box.x, kept.box.y}, 0);
      BatchedRenderer{}.render(buffer, fonts);
    });
    check(live.has_value() && stored.has_value(),
          std::string("both frames read back (") + path + ")");
    if (!live || !stored)
      continue;
    const auto [count, worst] = differences(*live, *stored, region);
    long ink = 0;
    for (int y = 30; y < 210; y++)
      for (int x = 30; x < 330; x++) {
        const Color c = pixel(*stored, x, y);
        ink += std::max({int(c.r), int(c.g), int(c.b)}) > 90;
      }
    printf("  %s: %zu lines, laid out %.1f tall, %ld ink pixels, %ld "
           "differing (worst %d)\n",
           path, kept.line_count(), kept.laid_out_height(), ink, count, worst);
    check(ink > 1000, std::string("the stored copy drew real glyphs (") + path + ")");
    check(count == 0,
          std::string("and they're the widget's pixels exactly (") + path + ")");
  }

  // Bubbles sized by the layout, drawn from a cache. This is the
  // transcript shape: nobody builds a row to find out how tall it is.
  PreparedTextCache cache(16);
  const std::vector<std::string> messages{
      "short one",
      "a longer message that wraps onto a second line in this column",
      "and a third, with enough words in it to take three lines and prove "
      "the bubble grew by a line rather than by a guess"};
  const auto bubble = [&](const std::string &message, float width) {
    PreparedTextRequest r;
    r.text = message;
    r.width = width;
    r.font = "face";
    r.font_size = 24.f;
    r.inset = Vector2Type{14.f, 0.f};
    r.overflow = TextOverflow::Wrap;
    r.line_height = 32.f;
    r.color = Color{238, 240, 244, 255};
    return cache.prepare(fonts, r);
  };
  std::vector<PreparedText> rows;
  for (const auto &m : messages)
    rows.push_back(bubble(m, 420.f));
  check(cache.misses() == 3, "three messages prepared");
  for (const auto &m : messages)
    bubble(m, 420.f);
  check(cache.hits() == 3, "and the next frame asked the cache");
  check(rows[0].laid_out_height() < rows[1].laid_out_height() &&
            rows[1].laid_out_height() < rows[2].laid_out_height(),
        "longer messages came out taller");
  check(rows[0].laid_out_size().x < 200.f, "the short bubble hugs its text");

  const auto shot = frame([&] {
    const Color grey{160, 166, 180, 255};
    PreparedTextRequest title;
    title.text = "Prepared text, sized before the row exists";
    title.width = 800.f;
    title.font = "face";
    title.font_size = 26.f;
    title.inset = Vector2Type{0.f, 0.f};
    title.color = grey;
    draw_prepared_text(fonts, prepare_text(fonts, title), {70, 36});

    float y = 110.f;
    const Color fills[]{Color{38, 44, 60, 255}, Color{34, 52, 46, 255},
                        Color{56, 42, 36, 255}};
    for (size_t i = 0; i < rows.size(); i++) {
      const Vector2Type size = rows[i].laid_out_size();
      const RectangleType panel{70.f, y, size.x, size.y + 20.f};
      draw_rectangle_rounded_px(panel, 14.f, fills[i]);
      // A find band from the stored rects, behind the glyphs, on the
      // row that has the words for it.
      if (i == 2) {
        const size_t at = rows[i].source.find("three lines");
        for (const auto &r :
             rows[i].rects_for(at, at + 11, {panel.x, panel.y + 10.f}))
          draw_rectangle(r, Color{70, 130, 220, 160});
      }
      draw_prepared_text(fonts, rows[i], {panel.x, panel.y + 10.f});
      PreparedTextRequest note;
      note.text = std::to_string(rows[i].line_count()) +
                  (rows[i].line_count() == 1 ? " line · " : " lines · ") +
                  std::to_string(static_cast<int>(size.y)) +
                  "px tall · " +
                  std::to_string(static_cast<int>(size.x)) + "px wide";
      note.width = 400.f;
      note.font = "face";
      note.font_size = 19.f;
      note.inset = Vector2Type{0.f, 0.f};
      note.color = grey;
      draw_prepared_text(fonts, prepare_text(fonts, note),
                         {540.f, panel.y + 12.f});
      y += panel.height + 26.f;
    }
    PreparedTextRequest foot;
    foot.text = "one layout, kept: the bubble, the band and the glyphs "
                "all read it";
    foot.width = 860.f;
    foot.font = "face";
    foot.font_size = 20.f;
    foot.inset = Vector2Type{0.f, 0.f};
    foot.color = grey;
    draw_prepared_text(fonts, prepare_text(fonts, foot), {70, 566});
  });
  check(shot.has_value(), "the bubbles read back");
  if (shot) {
    // Ink inside the first bubble and none in the gap the layout said
    // was empty. A height that drifted by a line would put glyphs there.
    const float first_bottom = 110.f + rows[0].laid_out_size().y + 20.f;
    long inside = 0, gap = 0;
    for (int y = 110; y < static_cast<int>(first_bottom); y++)
      for (int x = 70; x < 500; x++)
        inside += pixel(*shot, x, y).r > 150;
    for (int y = static_cast<int>(first_bottom) + 2;
         y < static_cast<int>(first_bottom) + 22; y++)
      for (int x = 70; x < 500; x++) {
        const Color c = pixel(*shot, x, y);
        gap += std::max({int(c.r), int(c.g), int(c.b)}) > 90;
      }
    printf("  bubble ink %ld, gap below it %ld\n", inside, gap);
    check(inside > 200, "the first bubble has its message in it");
    check(gap == 0, "and nothing spilled into the gap below");
    if (const char *path = std::getenv("AH_PREPARED_TEXT_SHOT"))
      check(capture_async::save_png(*shot, path), "shot written");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
