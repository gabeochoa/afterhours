// The audit over a game's own text, driven with the font this repo ships.
// Roboto covers the accented Latin a locale needs and none of the Japanese,
// which is exactly the answer a locale check has to give before release.
#include <afterhours/src/glyph_audit.h>

#include <cstdio>
#include <filesystem>
#include <fstream>

using namespace afterhours;
namespace fs = std::filesystem;

static int checks = 0, failures = 0;
static void check(bool ok, const char *what) {
  ++checks;
  if (!ok) { ++failures; std::fprintf(stderr, "  FAIL: %s\n", what); }
}

int main() {
  const fs::path repo = fs::path(__FILE__).parent_path().parent_path();
  font_coverage::Ranges roboto;
  check(font_coverage::parse_file(
            (repo / "src/assets/fonts/Roboto-Regular.ttf").c_str(), roboto),
        "the bundled font's cmap parses");

  const fs::path dir = fs::temp_directory_path() / "afterhours-glyph-audit";
  fs::remove_all(dir);
  fs::create_directories(dir / "locales");
  std::ofstream(dir / "locales/fr.txt") << "Crème brûlée — prêt\n";
  std::ofstream(dir / "locales/ja.txt") << "ok\nこんにちは、こんにちは\n";
  { // A binary file in the same folder gets skipped, not audited.
    std::ofstream bin(dir / "sprite.png", std::ios::binary);
    bin << std::string("PNG\0\0\xe3\x81\x93", 9);
  }

  const auto report = glyph_audit::audit_paths({dir}, roboto);
  check(report.files_scanned == 2, "both locale files scanned");
  check(report.files_skipped == 1, "the PNG skipped");
  check(!report.clean(), "Japanese isn't in Roboto");
  bool saw_ko = false, saw_accent = false, saw_newline = false;
  for (const auto &m : report.missing) {
    if (m.codepoint == 0x3053) { // こ, twice on line 2
      saw_ko = true;
      check(m.count == 2, "every use counted");
      check(m.first_line == 2, "first use line reported");
      check(fs::path(m.first_file).filename() == "ja.txt", "and its file");
    }
    if (m.codepoint == 0xE8) saw_accent = true; // è
    if (m.codepoint < 0x20) saw_newline = true;
  }
  check(saw_ko, "missing kana reported by codepoint");
  check(!saw_accent, "covered accents aren't reported");
  check(!saw_newline, "control characters aren't a font's job");

  // A second face that covers the kana clears the report: any shipped face
  // will do, because the renderer falls back between them.
  const auto both = glyph_audit::merge({roboto, {{0x3000, 0x30FF}}});
  check(glyph_audit::audit_paths({dir}, both).clean(),
        "a fallback face covering the kana makes it clean");

  // Invisible modifiers and truncated UTF-8 don't become findings.
  std::ofstream(dir / "locales/ja.txt", std::ios::trunc)
      << "a\xe2\x80\x8d" "b \xe3\x81"; // ZWJ, then a cut-off sequence
  check(glyph_audit::audit_paths({dir}, roboto).clean(),
        "joiners and truncated sequences aren't missing glyphs");

  fs::remove_all(dir);
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}
