// graphics::measure_text(text, fontSize) at a full atlas (hanabi #350).
//
// The UI measurement was fixed earlier and this one was left on
// fonsTextBounds, which asks the atlas for each glyph and omits the refused
// ones. The fixture has to prove the atlas really is refusing glyphs, or a
// correct width proves nothing, so the test also reads the short answer
// bounds still gives for the same string.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include <cmath>
#include <cstdio>
#include <string>

namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

// Rasterise through the iterator rather than fonsDrawText: this context has
// sokol's render callbacks, and drawing outside a pass would leave vertices
// in a sokol_gl context for a frame nobody asked for.
static void pack(FONScontext *ctx, const char *text) {
  FONStextIter iter;
  FONSquad quad{};
  if (fonsTextIterInit(ctx, &iter, 0, 0, text, nullptr))
    while (fonsTextIterNext(ctx, &iter, &quad)) {
    }
}

int main() {
  g::Config config;
  config.display = g::DisplayMode::Headless;
  config.width = 64;
  config.height = 64;
  config.title = "legacy measure";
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

  const char *text = "AVATAR wide words 0123456789";
  const int expected = g::measure_text(text, 32);
  check(expected > 100, "a roomy atlas measures a real width");
  check(expected == static_cast<int>(std::ceil(
                        afterhours::measure_text(font, text, 32.f, 1.f).x)),
        "and it is the width the UI measures");

  // An atlas far too small for the string, with the expanding error callback
  // replaced by a counter: this is the 4096 cap, at a size a test can reach.
  check(fonsResetAtlas(ctx, 32, 32) != 0, "atlas resets tiny");
  int refused = 0;
  fonsSetErrorCallback(
      ctx,
      [](void *p, int error, int) {
        if (error == FONS_ATLAS_FULL)
          ++*static_cast<int *>(p);
      },
      &refused);
  fonsSetFont(ctx, font.id);
  fonsSetAlign(ctx, FONS_ALIGN_LEFT | FONS_ALIGN_TOP);
  fonsSetSize(ctx, 32.f);
  fonsSetSpacing(ctx, 0.f);
  pack(ctx, text);
  check(refused > 0, "the atlas really is refusing glyphs");

  // Not the memo answering: clear it, then measure cold against the full
  // atlas.
  afterhours::measure_memo::clear();
  const int refused_before = refused;
  check(g::measure_text(text, 32) == expected,
        "a refused glyph no longer shortens the measurement");
  check(refused == refused_before,
        "measuring does not go to the atlas at all");
  const auto hits = afterhours::measure_memo::hits();
  check(g::measure_text(text, 32) == expected, "and again");
  check(afterhours::measure_memo::hits() == hits + 1,
        "the legacy call shares the UI memo instead of memoising nothing");

  // The control: what this used to return, from the same state.
  fonsSetFont(ctx, font.id);
  fonsSetSize(ctx, 32.f);
  fonsSetSpacing(ctx, 0.f);
  const float bounds = fonsTextBounds(ctx, 0, 0, text, nullptr, nullptr);
  check(bounds > 0.f && bounds < static_cast<float>(expected),
        "bounds is still short here, so the fixture could have failed");

  // A codepoint the face does not cover measures the placeholder that draws.
  const char *snowman = "a\xE2\x98\x83" "b";
  afterhours::measure_memo::clear();
  check(g::measure_text(snowman, 32) ==
            static_cast<int>(std::ceil(
                afterhours::measure_text(font, snowman, 32.f, 1.f).x)),
        "an uncovered codepoint measures what will draw");
  check(g::measure_text(snowman, 32) > g::measure_text("ab", 32),
        "and the placeholder takes room");

  check(g::measure_text(nullptr, 32) == 0, "null text measures nothing");
  check(g::measure_text(text, 0) == 0 && g::measure_text(text, -8) == 0,
        "a non-positive size measures nothing");
  check(g::measure_text("", 32) == 0, "empty text measures nothing");

  check(fonsResetAtlas(ctx, 2048, 2048) != 0, "atlas restores");
  afterhours::measure_memo::clear();
  check(g::measure_text(text, 32) == expected,
        "the same answer before, during and after exhaustion");

  g::shutdown();
  std::printf("sokol_legacy_measure_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures ? 1 : 0;
}
