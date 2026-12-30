// translation_plural_test.cpp
// CLDR plural selection, typed params, and missing keys warning once.

#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/translation.h>

#include <algorithm>
#include <cstdio>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace afterhours;
using namespace afterhours::translation;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *expr, int line) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
  }
}
#define CHECK(expr) check((expr), #expr, __LINE__)

namespace {
enum class Key { Coins, Lives, Absent };
enum class Param { count, time, name, flag };
enum class FontID { Default };
struct FontNameGetter {
  std::string operator()(FontID) const { return "default"; }
};
using Plugin = translation_plugin<Key, Param, FontID, FontNameGetter>;
using TS = Plugin::TranslatableStringType;

struct MockFontManager {
  std::vector<int> captured;
  void load_font_with_codepoints(const std::string &, const char *,
                                 const int *codepoints, int count) {
    captured.assign(codepoints, codepoints + count);
  }
  bool contains(int cp) const {
    return std::find(captured.begin(), captured.end(), cp) != captured.end();
  }
};

int warnings = 0;
void count_warning(const char *level, const char *) {
  if (level && std::string_view(level).find("WARN") != std::string_view::npos)
    warnings++;
}

Plugin::ProvidesTranslation catalog() {
  Plugin::ProvidesTranslation p;
  p.translations[Language::English][Key::Coins] =
      TS("{count} coins", "Shop price")
          .with_plural(PluralCategory::One, "{count} coin");
  p.translations[Language::English][Key::Lives] = TS(std::string("lives: {}"));
  p.translations[Language::Arabic][Key::Coins] =
      TS(std::string("{count} other"))
          .with_plural(PluralCategory::Zero, "zero")
          .with_plural(PluralCategory::One, "one")
          .with_plural(PluralCategory::Two, "two")
          .with_plural(PluralCategory::Few, "{count} few")
          .with_plural(PluralCategory::Many, "{count} many");
  return p;
}

std::string coins(Plugin::ProvidesTranslation &p, long long n) {
  return p.get_plural_string(Key::Coins, Param::count, n);
}
} // namespace

int main() {
  // Boundaries checked against ICU's PluralRules for en/ko/ja/th/ar.
  const std::vector<std::pair<long long, PluralCategory>> arabic = {
      {-100, PluralCategory::Other}, {-11, PluralCategory::Many},
      {-3, PluralCategory::Few},     {-2, PluralCategory::Two},
      {-1, PluralCategory::One},     {0, PluralCategory::Zero},
      {1, PluralCategory::One},      {2, PluralCategory::Two},
      {3, PluralCategory::Few},      {10, PluralCategory::Few},
      {11, PluralCategory::Many},    {99, PluralCategory::Many},
      {100, PluralCategory::Other},  {102, PluralCategory::Other},
      {103, PluralCategory::Few},    {110, PluralCategory::Few},
      {111, PluralCategory::Many},   {200, PluralCategory::Other},
  };
  for (const auto &[n, want] : arabic)
    CHECK(plural_category(Language::Arabic, n) == want);
  CHECK(plural_category(Language::English, 1) == PluralCategory::One);
  CHECK(plural_category(Language::English, -1) == PluralCategory::One);
  CHECK(plural_category(Language::English, 0) == PluralCategory::Other);
  for (const Language language :
       {Language::Korean, Language::Japanese, Language::Thai})
    for (const long long n : {-1LL, 0LL, 1LL, 2LL, 100LL})
      CHECK(plural_category(language, n) == PluralCategory::Other);
  CHECK(plural_category(Language::Arabic,
                        std::numeric_limits<long long>::min()) ==
        PluralCategory::Few);

  auto p = catalog();
  CHECK(coins(p, 1) == "1 coin");
  CHECK(coins(p, -1) == "-1 coin");
  CHECK(coins(p, 0) == "0 coins");
  CHECK(coins(p, 3) == "3 coins");
  // A catalog with no forms, and a positional placeholder (Kart's shape).
  CHECK(std::string(p.get_plural_string(Key::Lives, Param::count, 1)) ==
        "lives: 1");

  p.current_language = Language::Arabic;
  CHECK(coins(p, 0) == "zero");
  CHECK(coins(p, 1) == "one");
  CHECK(coins(p, 2) == "two");
  CHECK(coins(p, 3) == "3 few");
  CHECK(coins(p, 11) == "11 many");
  CHECK(coins(p, 100) == "100 other");
  CHECK(coins(p, 103) == "103 few");

  // Japanese is absent, so English supplies the message and its rules:
  // Japanese rules would have said "1 coins".
  p.current_language = Language::Japanese;
  CHECK(coins(p, 1) == "1 coin");

  // A category nobody wrote falls back to Other, and Other is the string.
  TS partial(std::string("{count} things"));
  partial.with_plural(PluralCategory::One, "one thing");
  TS few = partial.for_count(Language::Arabic, 3);
  few.set_param(Param::count, 3);
  CHECK(few.format() == "3 things");
  partial.with_plural(PluralCategory::Other, "{count} items");
  CHECK(partial.get_text() == "{count} items");
  CHECK(partial.plural_forms().size() == 1);
  // A One form in a language that never selects it stays unselected.
  CHECK(partial.for_count(Language::Korean, 1).get_text() == "{count} items");

  // Missing warns once per language and key, however many frames ask.
  const auto previous_sink = log_sink_fn;
  log_sink_fn = count_warning;
  warnings = 0;
  p.current_language = Language::English;
  bool missing = true;
  for (int i = 0; i < 60; i++)
    missing &= p.get_string(Key::Absent) == "MISSING_TRANSLATION";
  CHECK(missing);
  CHECK(warnings == 1);
  p.current_language = Language::Arabic;
  CHECK(std::string(p.get_plural_string(Key::Absent, Param::count, 1)) ==
        "MISSING_TRANSLATION");
  CHECK(warnings == 2);
  log_sink_fn = previous_sink;

  // Params keep their type, so translator specifiers work.
  TS typed(std::string("{time:.1f}s {count:03} {flag} {name}"));
  typed.set_param(Param::time, 3.256)
      .set_param(Param::count, 7)
      .set_param(Param::flag, true)
      .set_param(Param::name, std::string("gabe"));
  CHECK(typed.format() == "3.3s 007 true gabe");
  CHECK(std::string(typed) == typed.format());
  TS flat(std::string("{time}"));
  flat.set_param(Param::time, 0.1f);
  CHECK(flat.format() == "0.1"); // not 0.10000000149011612
  TS letter(std::string("{name}"));
  letter.set_param(Param::name, 'a');
  CHECK(letter.format() == "a");
  TS big(std::string("{count}"));
  big.set_param(Param::count, std::numeric_limits<unsigned long long>::max());
  CHECK(big.format() == "18446744073709551615");
  TS twice(std::string("{count} of {count}"));
  twice.set_param(Param::count, 3);
  CHECK(twice.format() == "3 of 3");
  TS nested(std::string("hi {name}"));
  nested.set_param(Param::name, TS(std::string("inner")));
  CHECK(nested.format() == "hi inner");

  // A map still renames, at set time and at format time; a param the map
  // never heard of keeps its enum name instead of vanishing.
  const std::map<Param, std::string> renamed{{Param::count, "total"}};
  TS mapped(std::string("{total} coins"));
  mapped.set_param(Param::count, 4, renamed);
  CHECK(mapped.format() == "4 coins");
  CHECK(mapped.format(renamed) == "4 coins");
  TS unmapped(std::string("{count} coins"));
  unmapped.set_param(Param::count, 4, std::map<Param, std::string>{});
  CHECK(unmapped.format() == "4 coins");

  // Inline tokens are checked in plural forms, like for like.
  Plugin::LanguageMap ok;
  ok[Language::English][Key::Coins] =
      TS(std::string("[icon:coin] {count} coins"))
          .with_plural(PluralCategory::One, "a coin");
  ok[Language::Arabic][Key::Coins] =
      TS(std::string("{count} [icon:coin]"))
          .with_plural(PluralCategory::One, "one")
          .with_plural(PluralCategory::Few, "[icon:coin] {count} few");
  CHECK(Plugin::inline_token_problems(ok).empty());
  ok[Language::Arabic][Key::Coins].with_plural(PluralCategory::Few,
                                                "{count} few");
  const auto problems = Plugin::inline_token_problems(ok);
  CHECK(problems.size() == 1);
  CHECK(problems[0].find("Arabic Coins Few") != std::string::npos);

  // The singleton path, and CJK glyphs that only a plural form uses.
  Plugin::LanguageMap translations = catalog().translations;
  translations[Language::Korean][Key::Coins] =
      TS(std::string("coins"))
          .with_plural(PluralCategory::One, std::string("\xF0\x9F\x8E\x89"));
  Entity &entity = EntityHelper::createEntity();
  Plugin::add_singleton_components(entity, translations, Language::English,
                                   {});
  CHECK(std::string(Plugin::get_plural_string(Key::Coins, Param::count, 1)) ==
        "1 coin");
  MockFontManager fonts;
  Plugin::load_cjk_fonts(fonts, std::string("font.ttf"), FontNameGetter{},
                         [](Language) { return FontID::Default; });
  CHECK(fonts.contains(0x1F389));
  EntityHelper::cleanup();

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}
