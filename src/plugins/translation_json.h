#pragma once

// Runtime translation files, so a string edit needs no recompile. A leaf
// header: translation.h users who build their LanguageMap in code do not
// take on the JSON parser, and targets that include this compile
// vendor/yyjson/yyjson.c as json.h asks.
//
// One file holding every language, or a directory of one file per locale:
//
//   { "English": { "Play": "Play",
//                  "Items": {"text": "{count} items",
//                            "description": "inventory line"} },
//     "ko":      { "Play": "..." } }
//
//   resources/i18n/English.json   { "Play": "Play", ... }
//   resources/i18n/ko.json        { "Play": "..." }
//
// Keys are StringKeyEnum names exactly as magic_enum spells them. Language
// names are enum names or en/ko/ja/th/ar. Loading is all or nothing: every
// problem in the input is reported and no partial map comes back, so a
// reload can never leave half of yesterday's strings beside half of today's.

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "json.h"
#include "translation.h"

namespace afterhours::translation {

template <typename Plugin> struct TranslationLoad {
  std::optional<typename Plugin::LanguageMap> translations;
  std::vector<std::string> problems;
  [[nodiscard]] bool ok() const { return translations.has_value(); }
};

namespace translation_json_detail {

inline std::optional<Language> language_named(std::string_view name) {
  if (auto exact = magic_enum::enum_cast<Language>(name))
    return exact;
  std::string lower(name);
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  for (const Language lang : magic_enum::enum_values<Language>()) {
    std::string candidate(magic_enum::enum_name(lang));
    std::transform(candidate.begin(), candidate.end(), candidate.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    if (candidate == lower)
      return lang;
  }
  if (lower == "en") return Language::English;
  if (lower == "ko") return Language::Korean;
  if (lower == "ja") return Language::Japanese;
  if (lower == "th") return Language::Thai;
  if (lower == "ar") return Language::Arabic;
  return std::nullopt;
}

template <typename Plugin>
void read_language(const Json &object, std::string_view where, Language language,
                   typename Plugin::LanguageMap &out,
                   std::vector<std::string> &problems) {
  using Key = typename Plugin::TranslationMap::key_type;
  if (!object.is_object()) {
    problems.push_back(std::string(where) + ": expected an object of strings");
    return;
  }
  if (out.contains(language)) {
    problems.push_back(std::string(where) + ": language " +
                       std::string(magic_enum::enum_name(language)) +
                       " is given twice");
    return;
  }
  typename Plugin::TranslationMap strings;
  for (const auto &[name, value] : object.items()) {
    const std::string at = std::string(where) + " " + name;
    const auto key = magic_enum::enum_cast<Key>(name);
    if (!key) {
      problems.push_back(at + ": no such string key");
      continue;
    }
    if (strings.contains(*key)) {
      problems.push_back(at + ": given twice");
      continue;
    }
    if (value.is_string()) {
      strings.emplace(*key, typename Plugin::TranslatableStringType(
                                value.get<std::string>()));
      continue;
    }
    if (!value.is_object()) {
      problems.push_back(at + ": expected a string or {text, description}");
      continue;
    }
    std::string text, description;
    bool have_text = false;
    for (const auto &[field, field_value] : value.items()) {
      if (field != "text" && field != "description") {
        problems.push_back(at + ": unknown field " + field);
      } else if (!field_value.is_string()) {
        problems.push_back(at + " " + field + ": expected a string");
      } else if (field == "text") {
        text = field_value.get<std::string>();
        have_text = true;
      } else {
        description = field_value.get<std::string>();
      }
    }
    if (!have_text) {
      problems.push_back(at + ": no text");
      continue;
    }
    strings.emplace(*key, typename Plugin::TranslatableStringType(text, description));
  }
  out.emplace(language, std::move(strings));
}

inline std::optional<std::string> read_file(const std::filesystem::path &path,
                                            std::vector<std::string> &problems) {
  std::ifstream in(path);
  if (!in) {
    problems.push_back(path.string() + ": cannot read");
    return std::nullopt;
  }
  std::stringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

inline std::optional<Json> parse(std::string_view text, std::string_view where,
                                 std::vector<std::string> &problems) {
  try {
    JsonParseOptions options;
    options.allow_comments = true;
    options.allow_trailing_commas = true;
    return Json::parse(text, options);
  } catch (const std::exception &e) {
    problems.push_back(std::string(where) + ": " + e.what());
    return std::nullopt;
  }
}

} // namespace translation_json_detail

template <typename Plugin>
TranslationLoad<Plugin> parse_translation_json(std::string_view text,
                                                std::string_view where = "translations") {
  TranslationLoad<Plugin> result;
  const auto root = translation_json_detail::parse(text, where, result.problems);
  if (!root)
    return result;
  if (!root->is_object()) {
    result.problems.push_back(std::string(where) +
                              ": expected an object of languages");
    return result;
  }
  typename Plugin::LanguageMap out;
  for (const auto &[name, value] : root->items()) {
    const auto language = translation_json_detail::language_named(name);
    if (!language) {
      result.problems.push_back(std::string(where) + " " + name +
                                ": no such language");
      continue;
    }
    translation_json_detail::read_language<Plugin>(
        value, std::string(where) + " " + name, *language, out, result.problems);
  }
  if (out.empty() && result.problems.empty())
    result.problems.push_back(std::string(where) + ": no languages");
  if (result.problems.empty())
    result.translations = std::move(out);
  return result;
}

template <typename Plugin>
TranslationLoad<Plugin>
load_translation_json(const std::filesystem::path &path) {
  TranslationLoad<Plugin> result;
  const auto text = translation_json_detail::read_file(path, result.problems);
  if (!text)
    return result;
  return parse_translation_json<Plugin>(*text, path.string());
}

template <typename Plugin>
TranslationLoad<Plugin>
load_translation_directory(const std::filesystem::path &dir) {
  TranslationLoad<Plugin> result;
  std::error_code ec;
  if (!std::filesystem::is_directory(dir, ec)) {
    result.problems.push_back(dir.string() + ": not a directory");
    return result;
  }
  std::vector<std::filesystem::path> files;
  for (const auto &entry : std::filesystem::directory_iterator(dir, ec))
    if (entry.path().extension() == ".json")
      files.push_back(entry.path());
  std::sort(files.begin(), files.end());
  typename Plugin::LanguageMap out;
  for (const auto &file : files) {
    const auto language =
        translation_json_detail::language_named(file.stem().string());
    if (!language) {
      result.problems.push_back(file.string() + ": no such language");
      continue;
    }
    const auto text = translation_json_detail::read_file(file, result.problems);
    if (!text)
      continue;
    const auto root =
        translation_json_detail::parse(*text, file.string(), result.problems);
    if (root)
      translation_json_detail::read_language<Plugin>(*root, file.string(),
                                                      *language, out,
                                                      result.problems);
  }
  if (files.empty())
    result.problems.push_back(dir.string() + ": no .json locales");
  if (result.problems.empty())
    result.translations = std::move(out);
  return result;
}

// Stage, then swap: a bad edit keeps the strings already on screen and says
// why. The current language and parameter names are not the file's to change.
template <typename Plugin>
std::vector<std::string>
reload_translations(typename Plugin::ProvidesTranslation &provides,
                    const std::filesystem::path &path) {
  std::error_code ec;
  auto loaded = std::filesystem::is_directory(path, ec)
                    ? load_translation_directory<Plugin>(path)
                    : load_translation_json<Plugin>(path);
  if (loaded.ok())
    provides.translations = std::move(*loaded.translations);
  return loaded.problems;
}

} // namespace afterhours::translation
