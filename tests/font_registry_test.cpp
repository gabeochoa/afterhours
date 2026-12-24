#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/font_registry.h>

#include <filesystem>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::fonts;
using ui_test::ImmTestHarness;

namespace {
bool exact(float a, float b) { return std::fabs(a - b) < 0.01f; }
std::string roboto() {
  for (const char *p : {"src/assets/fonts/Roboto-Regular.ttf",
                        "../src/assets/fonts/Roboto-Regular.ttf"})
    if (std::filesystem::exists(p))
      return p;
  return "";
}
} // namespace

TEST(packs_cover_their_scripts_and_expand_sorted) {
  CHECK(packs::ascii().contains('A'));
  CHECK(packs::ascii().contains(0x2026)); // ellipsis UI copy uses
  CHECK(packs::korean().contains(0xAC00));
  CHECK(packs::japanese_kana().contains(0x3042));
  // Shaping emits presentation forms; a pack without them cannot draw it.
  CHECK(packs::arabic().contains(0xFE8D));
  CHECK(packs::hebrew().contains(0x05D0));
  CHECK(packs::symbols().contains(0x2318));
  CHECK(!packs::ascii().contains(0xAC00));

  const auto all = expand({packs::latin(), packs::ascii(), packs::greek()});
  CHECK(std::is_sorted(all.begin(), all.end()));
  CHECK(std::adjacent_find(all.begin(), all.end()) == all.end());
  // Declaration order does not change the atlas.
  CHECK(all == expand({packs::greek(), packs::ascii(), packs::latin()}));
}

TEST(from_text_is_exactly_the_strings_codepoints) {
  const auto pack = packs::from_text("baba \xE3\x81\x82\xE3\x81\x82!");
  const auto cps = expand({pack});
  CHECK(cps.size() == 5); // a b space あ !
  CHECK(pack.contains(0x3042));
  CHECK(pack.contains('a') && pack.contains('!'));
  CHECK(!pack.contains('c'));
  // Control characters are not glyphs anyone packs.
  CHECK(expand({packs::from_text("a\nb\t")}).size() == 2);
}

TEST(declaration_mistakes_are_named_before_files) {
  FontRegistry registry;
  registry.add({.name = "sans", .path = "x.ttf", .aliases = {"ui"}});
  registry.add({.name = "ui", .path = "y.ttf"});
  registry.add({.name = "pathless"});
  const auto problems = registry.problems();
  CHECK(problems.size() == 2);
  FontManager fonts;
  const auto report = registry.load(fonts);
  CHECK(!report.ok());
  CHECK(report.loaded.empty()); // nothing half-loaded
  CHECK(registry.find("sans") != nullptr);
}

TEST(the_table_loads_faces_packs_and_aliases) {
  const std::string path = roboto();
  CHECK(!path.empty());
  if (path.empty())
    return;
  FontRegistry registry;
  registry.add({.name = "sans",
                .path = path,
                .packs = {packs::latin(), packs::symbols()},
                .aliases = {"ui", "default-ish"}});
  registry.add({.name = "missing", .path = "/nope/not-a-font.ttf"});
  FontManager fonts;
  const auto report = registry.load(fonts);
  CHECK(report.loaded.size() == 1);
  CHECK(report.failed.size() == 1);
  if (report.failed.size() == 1) {
    CHECK(report.failed[0].first == "missing");
    CHECK(report.failed[0].second.find("no file") != std::string::npos);
  }
  CHECK(fonts.fonts.contains("sans"));
  CHECK(fonts.fonts.contains("ui"));
  CHECK(fonts.has_glyph("sans", 'A'));
  // An alias is the same face: unloading it does not free the original.
  CHECK(fonts.unload_font("ui"));
  CHECK(fonts.fonts.contains("sans"));
  CHECK(fonts.has_glyph("sans", 'A'));
}

TEST(the_mock_font_has_known_advances_by_class) {
  const MockFont mock;
  // Ordinary, narrow, wide, space: not one width per byte.
  CHECK(exact(mock.measure("a", 20.f, 0.f).x, 10.f));
  CHECK(exact(mock.measure("i", 20.f, 0.f).x, 5.f));
  CHECK(exact(mock.measure("m", 20.f, 0.f).x, 18.f));
  CHECK(exact(mock.measure(" ", 20.f, 0.f).x, 5.f));
  // Digits tabular, so a column of numbers lines up in a test too.
  CHECK(exact(mock.measure("111", 20.f, 0.f).x,
              mock.measure("999", 20.f, 0.f).x));
  // CJK is an em, not a third of one; bytes are not characters.
  CHECK(exact(mock.measure("\xE3\x81\x82", 20.f, 0.f).x, 20.f));
  CHECK(exact(mock.measure("\xE3\x81\x82\xE3\x81\x84", 20.f, 0.f).x, 40.f));
  // A combining mark rides its letter.
  CHECK(exact(mock.measure("e\xCC\x81", 20.f, 0.f).x, 10.f));
  // Spacing is pixels between codepoints.
  CHECK(exact(mock.measure("aa", 20.f, 1.f).x, 21.f));
  CHECK(exact(mock.measure("a", 20.f, 5.f).x, 10.f));
  CHECK(exact(mock.measure("anything", 20.f).y, 20.f));
  CHECK(mock.measure("", 20.f).x == 0.f);
  CHECK(mock.measure("a", 0.f).x == 0.f);
}

TEST(installing_the_mock_replaces_measurement_everywhere) {
  ImmTestHarness h;
  auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>();
  CHECK(cache != nullptr);
  if (!cache)
    return;
  const float before = cache->measure("im", "whatever", 20.f, 0.f).x;
  install_mock_font(*cache);
  const float after = cache->measure("im", "whatever", 20.f, 0.f).x;
  CHECK(exact(after, 5.f + 18.f));
  CHECK(!exact(before, after)); // the harness stub really was replaced
  // Every name answers the same: no machine face can leak into a layout.
  CHECK(exact(cache->measure("im", "a-real-font", 20.f, 0.f).x, after));
  CHECK(exact(measure_text_line("im", "whatever", 20.f, 0.f).x, after));
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("font registry");
  graphics::shutdown();
  return result;
}
