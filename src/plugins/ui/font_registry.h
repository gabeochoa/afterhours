#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "text_cache.h"
#include "text_units.h"
#include "ui_core_components.h"

namespace afterhours {
namespace ui {
namespace fonts {

struct CodepointPack {
  std::string name;
  std::vector<std::pair<int, int>> ranges; // inclusive
  std::vector<int> singles;

  size_t size() const {
    size_t n = singles.size();
    for (auto [lo, hi] : ranges)
      if (hi >= lo)
        n += static_cast<size_t>(hi - lo + 1);
    return n;
  }
  bool contains(int cp) const {
    for (auto [lo, hi] : ranges)
      if (cp >= lo && cp <= hi)
        return true;
    return std::find(singles.begin(), singles.end(), cp) != singles.end();
  }
};

namespace packs {
inline CodepointPack ascii() {
  return {"ascii", {{0x20, 0x7E}}, {0x2026, 0x2013, 0x2014, 0x2018, 0x2019,
                                     0x201C, 0x201D, 0x00A0, 0xFFFD}};
}
inline CodepointPack latin() {
  return {"latin",
          {{0x20, 0x7E}, {0xA0, 0x24F}, {0x1E00, 0x1EFF}, {0x2000, 0x206F}},
          {0xFFFD}};
}
inline CodepointPack greek() { return {"greek", {{0x370, 0x3FF}}, {}}; }
inline CodepointPack cyrillic() {
  return {"cyrillic", {{0x400, 0x4FF}, {0x500, 0x52F}}, {}};
}
inline CodepointPack hebrew() {
  return {"hebrew", {{0x590, 0x5FF}, {0xFB1D, 0xFB4F}}, {}};
}
inline CodepointPack arabic() {
  return {"arabic",
          {{0x600, 0x6FF}, {0x750, 0x77F}, {0xFB50, 0xFDFF}, {0xFE70, 0xFEFF}},
          {}};
}
inline CodepointPack thai() { return {"thai", {{0xE00, 0xE7F}}, {}}; }
inline CodepointPack japanese_kana() {
  return {"japanese_kana",
          {{0x3000, 0x303F}, {0x3040, 0x309F}, {0x30A0, 0x30FF},
           {0x31F0, 0x31FF}, {0xFF65, 0xFF9F}},
          {}};
}
inline CodepointPack korean() {
  return {"korean", {{0x1100, 0x11FF}, {0x3130, 0x318F}, {0xAC00, 0xD7AF}}, {}};
}
inline CodepointPack cjk() {
  return {"cjk", {{0x4E00, 0x9FFF}, {0x3400, 0x4DBF}, {0xF900, 0xFAFF}}, {}};
}
inline CodepointPack symbols() {
  return {"symbols",
          {{0x2190, 0x21FF}, {0x2300, 0x23FF}, {0x25A0, 0x25FF},
           {0x2600, 0x26FF}, {0x2700, 0x27BF}},
          {0x2318, 0x2325, 0x2326, 0x23CE, 0x21E7, 0x23E3}};
}

inline CodepointPack from_text(std::string_view text,
                               std::string name = "text") {
  CodepointPack pack;
  pack.name = std::move(name);
  std::set<int> seen;
  for (size_t i = 0; i < text.size();) {
    const uint32_t cp = text_units_detail::decode(text, i);
    if (cp >= 0x20)
      seen.insert(static_cast<int>(cp));
  }
  pack.singles.assign(seen.begin(), seen.end());
  return pack;
}
} // namespace packs

inline std::vector<int> expand(const std::vector<CodepointPack> &packs_) {
  std::set<int> all;
  for (const CodepointPack &pack : packs_) {
    for (auto [lo, hi] : pack.ranges)
      for (int cp = lo; cp <= hi; cp++)
        all.insert(cp);
    for (int cp : pack.singles)
      all.insert(cp);
  }
  return {all.begin(), all.end()};
}

struct FontDef {
  std::string name;
  std::string path;
  std::vector<CodepointPack> packs;
  int load_size = 0; // 0: the backend's own
  std::vector<std::string> aliases;
};

struct RegistryReport {
  std::vector<std::string> loaded;
  std::vector<std::pair<std::string, std::string>> failed;
  bool ok() const { return failed.empty(); }
};

struct FontRegistry {
  std::vector<FontDef> defs;

  FontRegistry &add(FontDef def) {
    defs.push_back(std::move(def));
    return *this;
  }
  const FontDef *find(const std::string &name) const {
    for (const FontDef &def : defs) {
      if (def.name == name)
        return &def;
      if (std::find(def.aliases.begin(), def.aliases.end(), name) !=
          def.aliases.end())
        return &def;
    }
    return nullptr;
  }
  std::vector<std::string> problems() const {
    std::vector<std::string> out;
    std::map<std::string, int> claims;
    for (const FontDef &def : defs) {
      if (def.name.empty())
        out.push_back("a font def has no name");
      if (def.path.empty())
        out.push_back(def.name + ": no path");
      claims[def.name]++;
      for (const std::string &alias : def.aliases)
        claims[alias]++;
    }
    for (const auto &[name, count] : claims)
      if (count > 1 && !name.empty())
        out.push_back(name + ": claimed " + std::to_string(count) + " times");
    return out;
  }

  RegistryReport load(FontManager &fonts) const {
    RegistryReport report;
    for (const std::string &problem : problems())
      report.failed.emplace_back("", problem);
    if (!report.failed.empty())
      return report;
    for (const FontDef &def : defs) {
      if (!std::filesystem::exists(def.path)) {
        report.failed.emplace_back(def.name, "no file at " + def.path);
        continue;
      }
      if (def.packs.empty()) {
        fonts.load_font(def.name, def.path.c_str());
      } else {
        std::vector<int> codepoints = expand(def.packs);
        fonts.load_font_with_codepoints(def.name, def.path.c_str(),
                                        codepoints.data(),
                                        static_cast<int>(codepoints.size()),
                                        def.load_size);
      }
      if (!fonts.fonts.contains(def.name)) {
        report.failed.emplace_back(def.name, "backend returned no face");
        continue;
      }
      for (const std::string &alias : def.aliases)
        fonts.load_font(alias, fonts.fonts.at(def.name));
      report.loaded.push_back(def.name);
    }
    return report;
  }
};

struct MockFont {
  float advance_em = 0.5f;      // ordinary letters
  float narrow_em = 0.25f;      // i l j punctuation
  float wide_em = 0.9f;         // m w capitals that sprawl
  float space_em = 0.25f;
  float digit_em = 0.6f;        // tabular: every digit the same
  float cjk_em = 1.0f;
  float emoji_em = 1.0f;
  float line_height_em = 1.0f;

  float advance(uint32_t cp) const {
    if (text_units_detail::is_extend(cp) || cp == 0x200D)
      return 0.f; // a mark rides its letter
    if (cp == ' ' || cp == 0x00A0 || cp == '\t')
      return space_em;
    if (cp >= '0' && cp <= '9')
      return digit_em;
    if ((cp >= 0x1100 && cp <= 0x11FF) || (cp >= 0x2E80 && cp <= 0x9FFF) ||
        (cp >= 0xAC00 && cp <= 0xD7AF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0xFF00 && cp <= 0xFF60))
      return cjk_em;
    if (cp >= 0x1F300 || (cp >= 0x2600 && cp <= 0x27BF))
      return emoji_em;
    switch (cp) {
    case 'i': case 'l': case 'j': case 'f': case 't': case 'r':
    case '.': case ',': case ':': case ';': case '!': case '|':
    case '\'': case '`': case '(': case ')': case '[': case ']':
      return narrow_em;
    case 'm': case 'w': case 'M': case 'W': case 'Q': case '@': case '%':
      return wide_em;
    default:
      return advance_em;
    }
  }

  Vector2Type measure(std::string_view text, float size,
                      float spacing = 1.f) const {
    if (size <= 0.f)
      return {0.f, 0.f};
    float ems = 0.f;
    size_t count = 0;
    for (size_t i = 0; i < text.size();) {
      const uint32_t cp = text_units_detail::decode(text, i);
      if (cp == '\n')
        continue;
      ems += advance(cp);
      count++;
    }
    const float gaps =
        count > 1 ? spacing * static_cast<float>(count - 1) : 0.f;
    return {ems * size + gaps, size * line_height_em};
  }
};

inline void install_mock_font(TextMeasureCache &cache, MockFont mock = {}) {
  cache.clear();
  cache.set_measure_function(
      [mock](std::string_view text, std::string_view, float size,
             float spacing) { return mock.measure(text, size, spacing); });
  measure_memo::invalidate();
#if defined(AFTER_HOURS_BACKEND_NONE) || defined(AFTER_HOURS_USE_NONE)
  set_measure_text_fn([mock](const char *text, float size, float spacing) {
    return mock.measure(text ? text : "", size, spacing);
  });
#endif
}

} // namespace fonts
} // namespace ui
} // namespace afterhours
