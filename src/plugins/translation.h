#pragma once

#include <cstdlib>

#include <fmt/args.h>
#include <fmt/format.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <functional>
#include <magic_enum/magic_enum.hpp>
#include <map>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "../core/base_component.h"
#include "../ecs.h"
#include "../core/entity_query.h"
#include "../developer.h"
#include "language.h" // translation::Language (kept here so existing users are unaffected)
#include "../logging.h"
#include "../warn_once.h"
#include "ui/inline_objects.h"
#include "ui/text_units.h"

namespace afterhours {
namespace translation {

// Language enum lives in language.h so enum-only consumers (ui/theme.h) avoid
// this file's fmt dependency.

template <typename ParamEnum> class TranslatableString {
public:
  static constexpr int MAX_LENGTH = 100;

  explicit TranslatableString() {}
  explicit TranslatableString(const std::string &s) : content(s) {}
  explicit TranslatableString(const std::string &s, const std::string &desc)
      : content(s), description(desc) {}
  explicit TranslatableString(const char *s, const char *desc)
      : content(s), description(desc) {}
  explicit TranslatableString(const std::string &s, bool ignore_translate)
      : content(s), no_translate(ignore_translate) {}

  [[nodiscard]] bool skip_translate() const { return no_translate; }
  [[nodiscard]] bool empty() const { return content.empty(); }
  [[nodiscard]] const char *debug() const { return content.c_str(); }
  [[nodiscard]] const char *underlying_TL_ONLY() const {
    return content.c_str();
  }

  [[nodiscard]] const std::string &str() const { return content; }
  [[nodiscard]] const std::string &get_description() const {
    return description;
  }

  [[nodiscard]] const std::string &get_text() const { return content; }
  [[nodiscard]] size_t size() const { return content.size(); }
  void resize(size_t len) { content.resize(len); }

  // The string itself is the Other form, and the fallback for a category
  // a locale didn't write, so existing catalogs are already plural-ready.
  auto &with_plural(PluralCategory category, std::string text) {
    if (category == PluralCategory::Other)
      content = std::move(text);
    else
      plurals[category] = std::move(text);
    return *this;
  }

  [[nodiscard]] const std::map<PluralCategory, std::string> &
  plural_forms() const {
    return plurals;
  }

  [[nodiscard]] TranslatableString for_count(Language language,
                                             long long count) const {
    const auto it = plurals.find(plural_category(language, count));
    TranslatableString out(it == plurals.end() ? content : it->second,
                           description);
    out.no_translate = no_translate;
    out.params = params;
    return out;
  }

  // Without a map the placeholder is the param's enum name, which is what
  // Kart's and Chef's maps spelled out by hand for every param.
  template <typename T>
  auto &set_param(const ParamEnum &param, const T &arg) {
    return store_param(param, std::string(magic_enum::enum_name(param)), arg);
  }

  template <typename T, typename ParamNameMap>
  auto &set_param(const ParamEnum &param, const T &arg,
                  const ParamNameMap &param_map) {
    return store_param(
        param,
        param_map.contains(param)
            ? param_map.at(param)
            : std::string(magic_enum::enum_name(param)),
        arg);
  }

  [[nodiscard]] bool is_formatted() const { return !params.empty(); }

  [[nodiscard]] fmt::dynamic_format_arg_store<fmt::format_context>
  get_params() const {
    return make_params(
        [](const ParamEnum &, const StoredParam &p) { return p.name; });
  }

  template <typename ParamNameMap>
  fmt::dynamic_format_arg_store<fmt::format_context>
  get_params(const ParamNameMap &param_map) const {
    return make_params([&](const ParamEnum &param, const StoredParam &) {
      return param_map.contains(param) ? param_map.at(param) : std::string{};
    });
  }

  [[nodiscard]] std::string format() const {
    return format_using([&] { return get_params(); });
  }

  template <typename ParamNameMap>
  std::string format(const ParamNameMap &param_map) const {
    return format_using([&] { return get_params(param_map); });
  }

  operator std::string() const { return format(); }

private:
  // Numbers stay numbers, so "{time:.1f}" reaches fmt typed. Float and
  // double stay apart: widening 0.1f prints 0.10000000149011612.
  using ParamValue = std::variant<std::string, bool, long long,
                                  unsigned long long, float, double>;
  struct StoredParam {
    std::string name;
    ParamValue value;
  };

  template <typename T> static ParamValue param_value(const T &arg) {
    using Value = std::decay_t<T>;
    if constexpr (std::is_same_v<Value, TranslatableString>) {
      return std::string(arg.underlying_TL_ONLY());
    } else if constexpr (std::is_same_v<Value, bool> ||
                         std::is_same_v<Value, float> ||
                         std::is_same_v<Value, double>) {
      return arg;
    } else if constexpr (std::is_integral_v<Value> &&
                         !std::is_same_v<Value, char>) {
      if constexpr (std::is_signed_v<Value>)
        return static_cast<long long>(arg);
      else
        return static_cast<unsigned long long>(arg);
    } else {
      return fmt::format("{}", arg);
    }
  }

  template <typename T>
  auto &store_param(const ParamEnum &param, std::string name, const T &arg) {
    params[param] = StoredParam{std::move(name), param_value(arg)};
    return *this;
  }

  template <typename NameFor>
  fmt::dynamic_format_arg_store<fmt::format_context>
  make_params(NameFor name_for) const {
    fmt::dynamic_format_arg_store<fmt::format_context> store;
    for (const auto &[param, stored] : params) {
      const std::string name = name_for(param, stored);
      if (name.empty())
        continue;
      std::visit(
          [&](const auto &value) {
            store.push_back(fmt::arg(name.c_str(), value));
          },
          stored.value);
    }
    return store;
  }

  template <typename GetParams>
  std::string format_using(GetParams get) const {
    if (skip_translate() || !is_formatted())
      return underlying_TL_ONLY();
    try {
      return fmt::vformat(underlying_TL_ONLY(), get());
    } catch (const std::exception &e) {
      // Translator typos must render the raw string, not throw mid-frame.
      log_error("translation format failed for \"{}\": {}",
                underlying_TL_ONLY(), e.what());
      return underlying_TL_ONLY();
    }
  }

  std::string content;
  std::string description;
  std::map<PluralCategory, std::string> plurals;
  std::map<ParamEnum, StoredParam> params;
  bool no_translate = false;
};

template <typename StringKeyEnum, typename ParamEnum, typename FontIDEnum,
          typename FontNameGetter>
struct translation_plugin : developer::Plugin {
  using TranslatableStringType = TranslatableString<ParamEnum>;
  using TranslationMap = std::map<StringKeyEnum, TranslatableStringType>;
  using LanguageMap = std::map<Language, TranslationMap>;

  struct ProvidesTranslation : BaseComponent {
    Language current_language = Language::English;
    LanguageMap translations;
    std::map<ParamEnum, std::string> param_name_map;

    ProvidesTranslation() = default;
    ProvidesTranslation(const LanguageMap &trans, const Language &lang,
                        const std::map<ParamEnum, std::string> &param_map)
        : current_language(lang), translations(trans),
          param_name_map(param_map) {}

    const TranslationMap &get_translations_for_language(Language lang) const {
      auto it = translations.find(lang);
      if (it != translations.end()) {
        return it->second;
      }
      auto english = translations.find(Language::English);
      if (english != translations.end()) {
        return english->second;
      }
      // No English fallback either; empty beats .at() throwing mid-frame.
      static std::atomic_bool logged = false;
      if (!logged.exchange(true))
        log_error("translations have no English fallback; lookups for "
                  "missing languages return MISSING_TRANSLATION");
      static const TranslationMap empty;
      return empty;
    }

    // The supplying language too: an English fallback takes English
    // plural rules, however the viewer is set.
    std::pair<Language, const TranslatableStringType *>
    find(StringKeyEnum key) const {
      const Language supplier = translations.contains(current_language)
                                    ? current_language
                                    : Language::English;
      const auto &strings = get_translations_for_language(current_language);
      const auto it = strings.find(key);
      if (it != strings.end())
        return {supplier, &it->second};
      // Once per language and key. Lookups run per frame, so a missing
      // string used to print sixty lines a second.
      warn_once(std::make_pair(current_language, key),
                "Translation not found for key: {}",
                magic_enum::enum_name(key));
      return {supplier, nullptr};
    }

    std::string get_string(StringKeyEnum key) const {
      const auto *found = find(key).second;
      return found ? found->get_text() : "MISSING_TRANSLATION";
    }

    TranslatableStringType get_translatable_string(StringKeyEnum key) const {
      const auto *found = find(key).second;
      return found ? *found
                   : TranslatableStringType("MISSING_TRANSLATION", true);
    }

    // Selection and the displayed count are the same number, so a screen
    // cannot pick the One form and show 3.
    TranslatableStringType get_plural_string(StringKeyEnum key,
                                             ParamEnum count_param,
                                             long long count) const {
      const auto [supplier, found] = find(key);
      if (!found)
        return TranslatableStringType("MISSING_TRANSLATION", true);
      TranslatableStringType out = found->for_count(supplier, count);
      out.set_param(count_param, count, param_name_map);
      return out;
    }
  };

  // Non-templated version for PluginCore concept compatibility
  static void add_singleton_components(Entity &) {
    // Note: For actual translation functionality, use the overload
    // that takes translations and language parameters.
  }

  static void add_singleton_components(
      Entity &entity, const LanguageMap &translations,
      const Language &default_language = Language::English,
      const std::map<ParamEnum, std::string> &param_name_map = {}) {
    entity.addComponent<ProvidesTranslation>(translations, default_language,
                                             param_name_map);
    EntityHelper::registerSingleton<ProvidesTranslation>(entity);
  }

  static void enforce_singletons(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<developer::EnforceSingleton<ProvidesTranslation>>());
  }

  static void register_update_systems(SystemManager &) {}

  // Inline tokens a locale dropped, renamed or invented, one line each.
  // Order doesn't matter -- moving the watermelon is the translator's job --
  // but the multiset has to match English. Run it in a test, not at boot:
  // a missing icon shouldn't stop a game starting.
  static std::vector<std::string>
  inline_token_problems(const LanguageMap &translations) {
    std::vector<std::string> out;
    const auto english = translations.find(Language::English);
    if (english == translations.end())
      return {"no English source to compare against"};
    for (const auto &[language, strings] : translations) {
      if (language == Language::English)
        continue;
      for (const auto &[key, source] : english->second) {
        const auto it = strings.find(key);
        if (it == strings.end())
          continue; // untranslated falls back, which isn't this check's job
        const auto differ = [](std::string_view text,
                               std::string_view against) {
          auto want = ui::inline_tokens(against);
          auto got = ui::inline_tokens(text);
          std::sort(want.begin(), want.end());
          std::sort(got.begin(), got.end());
          return want != got;
        };
        if (differ(it->second.get_text(), source.get_text()))
          out.push_back(fmt::format(
              "{} {}: inline tokens differ from English",
              magic_enum::enum_name(language), magic_enum::enum_name(key)));
        for (const auto &[category, text] : it->second.plural_forms()) {
          const auto english_form = source.plural_forms().find(category);
          const std::string &against =
              english_form == source.plural_forms().end()
                  ? source.get_text()
                  : english_form->second;
          if (differ(text, against))
            out.push_back(fmt::format(
                "{} {} {}: inline tokens differ from English",
                magic_enum::enum_name(language), magic_enum::enum_name(key),
                magic_enum::enum_name(category)));
        }
      }
    }
    return out;
  }

  static std::string get_string(StringKeyEnum key) {
    auto *provides = EntityHelper::get_singleton_cmp<ProvidesTranslation>();
    if (!provides) {
      log_error("Translation plugin not initialized");
      return "MISSING_TRANSLATION";
    }
    return provides->get_string(key);
  }

  static TranslatableStringType get_translatable_string(StringKeyEnum key) {
    auto *provides = EntityHelper::get_singleton_cmp<ProvidesTranslation>();
    if (!provides) {
      log_error("Translation plugin not initialized");
      return TranslatableStringType("MISSING_TRANSLATION", true);
    }
    return provides->get_translatable_string(key);
  }

  static TranslatableStringType
  get_plural_string(StringKeyEnum key, ParamEnum count_param, long long count) {
    auto *provides = EntityHelper::get_singleton_cmp<ProvidesTranslation>();
    if (!provides) {
      log_error("Translation plugin not initialized");
      return TranslatableStringType("MISSING_TRANSLATION", true);
    }
    return provides->get_plural_string(key, count_param, count);
  }

  static void set_language(Language language) {
    auto *provides = EntityHelper::get_singleton_cmp<ProvidesTranslation>();
    if (!provides) {
      log_error("Translation plugin not initialized");
      return;
    }
    provides->current_language = language;
    std::string lang_name = get_language_name(language);
    log_trace("Language set to: {}", lang_name.c_str());
  }

  static Language get_language() {
    auto *provides = EntityHelper::get_singleton_cmp<ProvidesTranslation>();
    if (!provides) {
      return Language::English;
    }
    return provides->current_language;
  }

  using FontIDMapper = std::function<FontIDEnum(Language)>;

  static FontIDEnum get_font_for_language(Language language,
                                          FontIDMapper mapper) {
    return mapper(language);
  }

  static std::string get_language_name(Language language) {
    return std::string(magic_enum::enum_name(language));
  }

  // Languages with strings actually registered, not every Language the
  // enum knows about: adding Thai/Arabic to the enum must not advertise
  // them in a game that never loaded a word of either.
  static std::vector<std::string> get_available_languages() {
    std::vector<std::string> languages;
    auto *provides = EntityHelper::get_singleton_cmp<ProvidesTranslation>();
    if (!provides) {
      return languages;
    }
    for (const auto &entry : provides->translations) {
      languages.push_back(std::string(magic_enum::enum_name(entry.first)));
    }
    return languages;
  }

  static size_t get_language_index(Language language) {
    auto index = magic_enum::enum_index(language);
    return index.value_or(0);
  }

  template <typename FontManager>
  static void
  load_cjk_fonts(FontManager &font_manager, const std::string &font_file,
                 FontNameGetter get_font_name, FontIDMapper font_id_mapper) {
    auto *provides = EntityHelper::get_singleton_cmp<ProvidesTranslation>();
    if (!provides) {
      log_error("Translation plugin not initialized");
      return;
    }

    std::set<int> all_codepoints;

    for (char c = 'A'; c <= 'Z'; ++c) {
      all_codepoints.insert(static_cast<int>(c));
    }
    for (char c = 'a'; c <= 'z'; ++c) {
      all_codepoints.insert(static_cast<int>(c));
    }
    for (char c = '0'; c <= '9'; ++c) {
      all_codepoints.insert(static_cast<int>(c));
    }

    const char punctuation[] = ".,!?;:()[]{}\"'`~@#$%^&*+-=_|\\/<>";
    for (char c : punctuation) {
      all_codepoints.insert(static_cast<int>(c));
    }

    for (const auto &lang : {Language::Korean, Language::Japanese}) {
      const auto &translations = provides->get_translations_for_language(lang);

      std::string all_chars;
      for (const auto &[key, value] : translations) {
        all_chars += value.get_text();
        for (const auto &form : value.plural_forms())
          all_chars += form.second;
      }

      std::string_view chars(all_chars);
      size_t pos = 0;
      while (pos < chars.size()) {
        const auto lead = static_cast<unsigned char>(chars[pos]);
        size_t expected = 0;
        if (lead < 0x80) {
          expected = 1;
        } else if ((lead & 0xE0) == 0xC0) {
          expected = 2;
        } else if ((lead & 0xF0) == 0xE0) {
          expected = 3;
        } else if (lead >= 0xF0) {
          expected = 4;
        }
        if (expected == 0 || pos + expected > chars.size()) {
          pos++;
          continue;
        }
        const uint32_t codepoint = ui::text_units_detail::decode(chars, pos);
        if (codepoint > 0) {
          all_codepoints.insert(static_cast<int>(codepoint));
        }
      }
    }

    if (!all_codepoints.empty()) {
      std::vector<int> codepoints(all_codepoints.begin(), all_codepoints.end());

      if (!font_file.empty() && codepoints.size() > 0) {
        FontIDEnum korean_font_id = font_id_mapper(Language::Korean);
        FontIDEnum japanese_font_id = font_id_mapper(Language::Japanese);
        std::string korean_font_name = get_font_name(korean_font_id);
        std::string japanese_font_name = get_font_name(japanese_font_id);

        font_manager.load_font_with_codepoints(
            korean_font_name, font_file.c_str(), codepoints.data(),
            static_cast<int>(codepoints.size()));

        font_manager.load_font_with_codepoints(
            japanese_font_name, font_file.c_str(), codepoints.data(),
            static_cast<int>(codepoints.size()));

        log_trace("Loaded CJK fonts with {} total codepoints for Korean and "
                  "Japanese support",
                  codepoints.size());
      } else {
        log_warn("Cannot load CJK fonts: font_file is empty or no "
                 "codepoints");
      }
    }
  }
};

// Note: translation_plugin is a template struct. To verify it satisfies
// PluginCore, instantiate the static_assert with your specific types:
//   static_assert(developer::PluginCore<
//       translation::translation_plugin<MyStringKey, MyParam, MyFontID,
//       MyFontNameGetter>>, "translation_plugin must implement the core plugin
//       interface");

template <typename StringKeyEnum, typename ParamEnum, typename FontIDEnum,
          typename FontNameGetter>
struct TranslationPlugin {
  using PluginType =
      translation_plugin<StringKeyEnum, ParamEnum, FontIDEnum, FontNameGetter>;
  typename PluginType::LanguageMap translations{};
  Language default_language = Language::English;
  std::map<ParamEnum, std::string> param_name_map{};

  void install(PluginContext &ctx) const {
    ctx.ensure_singleton<typename PluginType::ProvidesTranslation>(
        translations, default_language, param_name_map);
  }
};

} // namespace translation
} // namespace afterhours
