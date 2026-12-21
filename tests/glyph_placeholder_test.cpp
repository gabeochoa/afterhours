#define FMT_HEADER_ONLY
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif
#include <fmt/format.h>
#include <cstdio>
#include <filesystem>
#include <string>
#define FONTSTASH_IMPLEMENTATION
#include <fontstash/fontstash.h>
#undef FONTSTASH_IMPLEMENTATION
#include <sokol/sokol_gfx.h>
#include <afterhours/src/backends/sokol/font_helper.h>

extern "C" float sapp_dpi_scale(void) { return 1.f; }
static int failures = 0;
static int checks = 0;
#define CHECK(condition) do { ++checks; if (!(condition)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition); ++failures; } } while (0)

// The missing-glyph warning arrives through the library's log sink, the way
// glyph_packing_test and notimplemented_log_test already listen. Counting
// lines that name a codepoint keeps the assertion off the exact wording.
static std::string &captured() {
  static std::string log;
  return log;
}
static void capture_log(const char *level, const char *message) {
  captured() += level;
  captured() += ' ';
  captured() += message;
  captured() += '\n';
}
static int warnings_for(const char *codepoint) {
  const std::string needle = std::string("[WARN] no loaded font has a glyph for ") + codepoint;
  int n = 0;
  for (size_t at = captured().find(needle); at != std::string::npos;
       at = captured().find(needle, at + needle.size()))
    ++n;
  return n;
}

static std::string visible(const char *text, bool has_fffd) {
  std::string out;
  const auto covered = [&](uint32_t cp) {
    return cp < 0x2000 || (has_fffd && cp == 0xFFFD);
  };
  return afterhours::font_coverage::visible_text(text, covered, out) ? out
                                                                     : text;
}

static void replacement_rules() {
  CHECK(visible("plain ascii", false) == "plain ascii");
  CHECK(visible("caf\xC3\xA9", false) == "caf\xC3\xA9");
  CHECK(visible("a\xE2\x98\x83" "b", false) == "a?b");
  CHECK(visible("a\xE2\x98\x83" "b", true) == "a\xEF\xBF\xBD" "b");
  CHECK(visible("\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7", false) == "?");
  CHECK(visible("\xF0\x9F\x87\xBA\xF0\x9F\x87\xB8\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7", false) == "??");
  CHECK(visible("\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD", false) == "?");
  CHECK(visible("x\xEF\xB8\x8F", false) == "x");
}

// Hanabi #48, sokol half. The coverage query, the visible replacement and
// the fallback mesh already ship; what was missing is the terminal line
// naming the character, which raylib has and sokol did not. These checks
// count real log lines, because "it warns" is the whole claim.
static void sokol_warns_once_per_missing_codepoint() {
  namespace md = afterhours::graphics::metal_detail;
  FONSparams params{};
  params.width = params.height = 1024;
  params.flags = FONS_ZERO_TOPLEFT;
  md::g_fons_ctx = fonsCreateInternal(&params);
  const auto fixtures = std::filesystem::path(AFTERHOURS_TEST_FIXTURES);
  const afterhours::Font font =
      afterhours::load_font_from_file((fixtures / "AtkinsonHyperlegible-Regular.ttf").c_str());
  CHECK(font.id != FONS_INVALID);
  // Atkinson has no arrows, no geometric shapes and no box drawing, which is
  // the coverage hole hanabi reported for Roboto. Archivo Narrow, loaded
  // later below, does have the arrows.
  CHECK(!afterhours::font_has_glyph(font, 0x2191));
  CHECK(!afterhours::font_has_glyph(font, 0x25B8));
  CHECK(afterhours::font_has_glyph(font, 0x00E9));

  captured().clear();
  log_sink_fn = capture_log;
  std::string storage;
  // A frame's worth of the same label, plus the measure that precedes every
  // draw. Both go through drawable_text, and neither may re-log.
  for (int frame = 0; frame < 100; ++frame) {
    afterhours::drawable_text(font.id, "Send  \xE2\x86\x91", storage);
    afterhours::measure_text(font, "Send  \xE2\x86\x91", 16.f + frame, 1.f);
  }
  CHECK(warnings_for("U+2191") == 1);

  // Per codepoint, not per string: a second label carrying the same missing
  // arrow and a new disclosure triangle adds exactly the triangle.
  afterhours::drawable_text(font.id, "\xE2\x86\x91 \xE2\x96\xB8 folded", storage);
  CHECK(warnings_for("U+2191") == 1);
  CHECK(warnings_for("U+25B8") == 1);

  // Text the face can draw is silent, accents included. A warning that
  // fires on correct text is a warning nobody reads.
  afterhours::drawable_text(font.id, "caf\xC3\xA9 \xE2\x80\x94 plain", storage);
  CHECK(captured().find("U+00E9") == std::string::npos);
  CHECK(captured().find("U+2014") == std::string::npos);

  // Characters the substitution drops on purpose are not missing glyphs: a
  // skin-tone modifier and a variation selector never reach the screen as
  // their own box, so naming them would be noise. The thumbs-up they rode
  // in on does, and gets its line.
  afterhours::drawable_text(font.id, "\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD x\xEF\xB8\x8F", storage);
  CHECK(warnings_for("U+1F44D") == 1);
  CHECK(captured().find("U+1F3FD") == std::string::npos);
  CHECK(captured().find("U+FE0F") == std::string::npos);

  // No font component in the key. A second face asked for a codepoint
  // already reported stays quiet, matching raylib's warn_once(0x110000+cp).
  const afterhours::Font narrow =
      afterhours::load_font_from_file((fixtures / "ArchivoNarrow-Regular.ttf").c_str());
  CHECK(narrow.id != FONS_INVALID);
  CHECK(!afterhours::font_has_glyph(narrow, 0x25B8));
  afterhours::drawable_text(narrow.id, "\xE2\x96\xB8 folded", storage);
  CHECK(warnings_for("U+25B8") == 1);

  // A codepoint a fallback face draws was never a box on screen, so it is
  // not a warning either. Archivo has U+2192 and Atkinson does not, and the
  // arrow now draws through the fallback mesh.
  CHECK(!afterhours::font_has_glyph(font, 0x2192));
  CHECK(afterhours::font_has_glyph(narrow, 0x2192));
  const char *arrow = "next \xE2\x86\x92";
  CHECK(afterhours::drawable_text(font.id, arrow, storage) == arrow);
  CHECK(captured().find("U+2192") == std::string::npos);

  log_sink_fn = nullptr;
  fonsDeleteInternal(md::g_fons_ctx);
  md::g_fons_ctx = nullptr;
  afterhours::reset_font_tracking(); // what shutdown does

  // A recreated context holds different faces, so it warns again rather than
  // inheriting a silence earned by faces that no longer exist. It also has
  // to substitute again: the allocator hands the freed context's address
  // straight back, so tracking that only compared pointers kept Archivo's
  // coverage for id 1 and called this arrow covered by a font that was gone.
  md::g_fons_ctx = fonsCreateInternal(&params);
  const afterhours::Font again =
      afterhours::load_font_from_file((fixtures / "AtkinsonHyperlegible-Regular.ttf").c_str());
  CHECK(again.id != FONS_INVALID);
  captured().clear();
  log_sink_fn = capture_log;
  CHECK(std::string(afterhours::drawable_text(again.id, "next \xE2\x86\x92", storage)) == "next ?");
  CHECK(warnings_for("U+2192") == 1);
  afterhours::drawable_text(again.id, "Send  \xE2\x86\x91", storage);
  CHECK(warnings_for("U+2191") == 1);
  log_sink_fn = nullptr;
  fonsDeleteInternal(md::g_fons_ctx);
  md::g_fons_ctx = nullptr;
}

static void sokol_measures_the_placeholder() {
  namespace md = afterhours::graphics::metal_detail;
  FONSparams params{};
  params.width = params.height = 1024;
  params.flags = FONS_ZERO_TOPLEFT;
  md::g_fons_ctx = fonsCreateInternal(&params);
  const auto path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) / "AtkinsonHyperlegible-Regular.ttf";
  const afterhours::Font font = afterhours::load_font_from_file(path.c_str());
  CHECK(font.id != FONS_INVALID);
  CHECK(!afterhours::font_has_glyph(font, 0x2603));

  const std::string repl = afterhours::font_has_glyph(font, 0xFFFD) ? "\xEF\xBF\xBD" : "?";
  std::string storage;
  CHECK(afterhours::drawable_text(font.id, "a\xE2\x98\x83" "b", storage) == "a" + repl + "b");
  const char *ascii = "abc";
  CHECK(afterhours::drawable_text(font.id, ascii, storage) == ascii);

  const float with_snowman = afterhours::measure_text(font, "a\xE2\x98\x83" "b", 32.f, 1.f).x;
  const float with_repl = afterhours::measure_text(font, ("a" + repl + "b").c_str(), 32.f, 1.f).x;
  const float bare = afterhours::measure_text(font, "ab", 32.f, 1.f).x;
  CHECK(with_snowman == with_repl);
  CHECK(with_snowman > bare);
  fonsDeleteInternal(md::g_fons_ctx);
  md::g_fons_ctx = nullptr;
}

int main() {
  replacement_rules();
  sokol_warns_once_per_missing_codepoint();
  sokol_measures_the_placeholder();
  std::printf("glyph_placeholder_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}
