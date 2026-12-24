#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/translation_json.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace afterhours;
using namespace afterhours::translation;

namespace {
enum class Key { Play, Items, Quit };
enum class Param { Count };
enum class FontID { Default };
struct FontNameGetter {
  std::string operator()(FontID) const { return "default"; }
};
using Plugin = translation_plugin<Key, Param, FontID, FontNameGetter>;
int run = 0, passed = 0;
void check(bool ok, const std::string &what) {
  ++run;
  if (ok) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
bool any_problem(const std::vector<std::string> &problems, std::string_view needle) {
  for (const auto &p : problems)
    if (p.find(needle) != std::string::npos) return true;
  return false;
}
void write(const fs::path &p, const std::string &text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p) << text;
}
} // namespace

int main() {
  const auto good = parse_translation_json<Plugin>(R"({
    // a translator's comment, and a trailing comma below
    "English": {"Play": "Play",
                "Items": {"text": "{count} items", "description": "inventory"}},
    "ko": {"Play": "플레이"},
  })");
  check(good.ok() && good.problems.empty(), "a good file loads");
  check(good.translations->at(Language::English).at(Key::Play).get_text() == "Play",
        "English string");
  check(good.translations->at(Language::English).at(Key::Items).get_description() ==
            "inventory",
        "description survives");
  check(good.translations->at(Language::Korean).at(Key::Play).get_text() == "플레이",
        "a locale code names its language, UTF-8 intact");
  check(good.translations->at(Language::Korean).count(Key::Quit) == 0,
        "a missing key stays missing for the fallback to answer");

  const auto bad = parse_translation_json<Plugin>(R"({
    "English": {"Play": "Play", "Nope": "?", "Items": 3, "Quit": {"description": "x"}},
    "Klingon": {"Play": "x"}
  })");
  check(!bad.ok(), "a bad file gives back no partial map");
  check(bad.problems.size() == 4, "every problem is reported, not the first");
  check(any_problem(bad.problems, "Nope: no such string key"), "unknown key named");
  check(any_problem(bad.problems, "Klingon"), "unknown language named");
  check(any_problem(bad.problems, "Items: expected a string"), "wrong type named");
  check(any_problem(bad.problems, "Quit: no text"), "missing text named");

  check(!parse_translation_json<Plugin>("{ not json").ok(), "malformed JSON refuses");
  check(!parse_translation_json<Plugin>("[]").ok(), "a list is not languages");
  check(!parse_translation_json<Plugin>("{}").ok(), "an empty file is not a locale");
  const auto twice = parse_translation_json<Plugin>(
      R"({"English": {"Play": "a", "Play": "b"}})");
  check(!twice.ok() && any_problem(twice.problems, "given twice"),
        "a duplicated key is a problem, not first-wins");
  const auto same_language = parse_translation_json<Plugin>(
      R"({"English": {"Play": "a"}, "en": {"Play": "b"}})");
  check(!same_language.ok(), "English and en together refuse");

  const fs::path base = fs::temp_directory_path() / "puz-translation-json";
  std::error_code ec;
  fs::remove_all(base, ec);
  write(base / "i18n" / "English.json", R"({"Play": "Play", "Quit": "Quit"})");
  write(base / "i18n" / "ja.json", R"({"Play": "プレイ"})");
  write(base / "i18n" / "notes.txt", "not a locale");
  const auto dir = load_translation_directory<Plugin>(base / "i18n");
  check(dir.ok() && dir.translations->size() == 2, "one file per locale");
  check(!load_translation_json<Plugin>(base / "missing.json").ok(),
        "a missing file refuses");
  check(!load_translation_directory<Plugin>(base / "nope").ok(),
        "a missing directory refuses");

  Plugin::ProvidesTranslation provides(*dir.translations, Language::Japanese,
                                       {{Param::Count, "count"}});
  check(provides.get_string(Key::Play) == "プレイ", "loaded strings are live");
  write(base / "i18n" / "ja.json", R"({"Play": "あそぶ", "Bogus": "x"})");
  const auto refused = reload_translations<Plugin>(provides, base / "i18n");
  check(!refused.empty(), "a bad reload says why");
  check(provides.get_string(Key::Play) == "プレイ",
        "and the strings on screen do not half-change");
  write(base / "i18n" / "ja.json", R"({"Play": "あそぶ"})");
  check(reload_translations<Plugin>(provides, base / "i18n").empty(),
        "a good reload applies");
  check(provides.get_string(Key::Play) == "あそぶ", "the edit is live, no recompile");
  check(provides.current_language == Language::Japanese &&
            provides.param_name_map.at(Param::Count) == "count",
        "reload keeps the language and parameter names");

  fs::remove_all(base, ec);
  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
