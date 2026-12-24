#pragma once

// What a font is, which codepoints it is asked for, and a font that does not
// exist on purpose.
//
// WM kept all three locally (font_config.h: a FontDef table, Korean/Japanese
// and inline-prompt codepoint generators, aliases and mock fonts), and
// translation.h still hand-collects codepoints out of its own tables. What
// is NOT here: families and nearest-face resolution, which is the font
// manager's job, or raw named font libraries for drawing. This is the
// declaration layer under both -- one table a screen, a test and a packer can
// read -- plus deterministic measurement for tests that must not depend on
// which faces a machine happens to have.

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

// A named set of codepoints, as ranges because that is how scripts come.
// Expand at load, not in a table somebody has to read.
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
// Printable ASCII plus the ellipsis and dashes UI copy actually uses.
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
  // Presentation forms included: shaping emits them, so a pack without them
  // loads a face that cannot draw its own shaped text.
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
// The whole blocks, named for what they cost: Hangul syllables alone are
// 11,172 glyphs, so most apps want from_text() over their own strings and
// these only when user text can be anything.
inline CodepointPack korean() {
  return {"korean", {{0x1100, 0x11FF}, {0x3130, 0x318F}, {0xAC00, 0xD7AF}}, {}};
}
inline CodepointPack cjk() {
  return {"cjk", {{0x4E00, 0x9FFF}, {0x3400, 0x4DBF}, {0xF900, 0xFAFF}}, {}};
}
// Arrows, shapes, dingbats and the keys a prompt bar draws.
inline CodepointPack symbols() {
  return {"symbols",
          {{0x2190, 0x21FF}, {0x2300, 0x23FF}, {0x25A0, 0x25FF},
           {0x2600, 0x26FF}, {0x2700, 0x27BF}},
          {0x2318, 0x2325, 0x2326, 0x23CE, 0x21E7, 0x23E3}};
}

// Exactly the codepoints some text uses: a translation table, a credits
// screen, a name list. The cheap answer for CJK in a game that knows its
// strings.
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

// Sorted, deduplicated codepoints for load_font_with_codepoints. Sorted
// because atlas packing that depends on declaration order makes two builds
// of the same table differ.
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
  // Other names this face answers to. An alias is the same face, not a
  // second load, so unloading one name does not free the other.
  std::vector<std::string> aliases;
};

struct RegistryReport {
  std::vector<std::string> loaded;
  // Name and reason, because "a font failed" at startup is not actionable.
  std::vector<std::pair<std::string, std::string>> failed;
  bool ok() const { return failed.empty(); }
};

// The table. Registration is declaration only -- nothing loads until load()
// -- so a test can read the same definitions a game ships without a GPU.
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
  // Declaration mistakes, before any file is touched: a name claimed twice
  // would otherwise be whichever load ran last.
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

// ---------------------------------------------------------------------------
// A deterministic mock font.
//
// Height-per-byte stubs make CJK a third of its real width, combining marks
// take room, and a flag emoji measure like a word, so layout tests pass on
// text no face would set that way. This is one shared answer with known
// advances by class: no machine fonts, no GPU, same numbers everywhere, and
// the classes a layout bug actually hides in.
// ---------------------------------------------------------------------------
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
    if (cp == 0x3000)
      return cjk_em;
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

  // Spacing is pixels between codepoints, as the backends take it (1 is
  // raylib's own gap). Height is the line, not the ink.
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

// Install the mock as the measure cache's face for every name, and drop what
// was measured against whatever came before. On the none backend the
// renderer measures through its own hook, so install there too or layout and
// draw disagree -- the exact split the test harness had to learn.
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
