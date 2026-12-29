#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "../../utf8.h"

namespace afterhours {
namespace ui {

enum struct TextUnit { Char, Word };

struct UnitSpan {
  size_t begin = 0;
  size_t end = 0;
  size_t size() const { return end - begin; }
};

namespace text_units_detail {

using utf8::decode;
using utf8::utf8_unit_length;

inline bool is_extend(uint32_t cp) {
  return (cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x1AB0 && cp <= 0x1AFF) ||
         (cp >= 0x1DC0 && cp <= 0x1DFF) || (cp >= 0x20D0 && cp <= 0x20FF) ||
         (cp >= 0xFE00 && cp <= 0xFE0F) || (cp >= 0xFE20 && cp <= 0xFE2F) ||
         (cp >= 0x1F3FB && cp <= 0x1F3FF) || (cp >= 0xE0100 && cp <= 0xE01EF) ||
         // Thai and Lao vowel signs and tone marks, Arabic and Hebrew
         // points: a cursor that lands inside one of these is broken.
         (cp >= 0x0E31 && cp <= 0x0E3A) || (cp >= 0x0E47 && cp <= 0x0E4E) ||
         (cp >= 0x0EB1 && cp <= 0x0EBC) || (cp >= 0x0EC8 && cp <= 0x0ECD) ||
         (cp >= 0x064B && cp <= 0x065F) || cp == 0x0670 ||
         (cp >= 0x05B0 && cp <= 0x05BD) || cp == 0x200D;
}

inline bool is_regional(uint32_t cp) { return cp >= 0x1F1E6 && cp <= 0x1F1FF; }
inline bool is_space(uint32_t cp) {
  return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == 0x00A0;
}


} // namespace text_units_detail

inline bool is_valid_utf8(std::string_view text) {
  for (size_t i = 0; i < text.size();) {
    bool valid = false;
    i += text_units_detail::utf8_unit_length(text, i, valid);
    if (!valid)
      return false;
  }
  return true;
}

// Invalid sequences become U+FFFD (maximal subpart); valid passes through.
inline std::string sanitize_utf8(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size();) {
    bool valid = false;
    const size_t n = text_units_detail::utf8_unit_length(text, i, valid);
    out += valid ? text.substr(i, n) : "\xEF\xBF\xBD";
    i += n;
  }
  return out;
}

inline size_t next_grapheme_end(std::string_view text, size_t i) {
  using namespace text_units_detail;
  if (i >= text.size())
    return text.size();
  uint32_t cp = decode(text, i);
  bool prev_zwj = false;
  int regional = is_regional(cp) ? 1 : 0;
  while (i < text.size()) {
    size_t peek = i;
    const uint32_t next = decode(text, peek);
    if (regional == 1 && is_regional(next)) {
      regional = 2;
      i = peek;
      continue;
    }
    if (is_extend(next) || prev_zwj) {
      prev_zwj = next == 0x200D;
      i = peek;
      continue;
    }
    break;
  }
  return i;
}

inline size_t prev_grapheme_start(std::string_view text, size_t pos) {
  size_t start = 0;
  for (size_t i = 0; i < pos && i < text.size();) {
    start = i;
    i = next_grapheme_end(text, i);
  }
  return start;
}

inline void split_graphemes(std::string_view text, std::vector<UnitSpan> &out) {
  out.clear();
  for (size_t i = 0; i < text.size();) {
    const size_t end = next_grapheme_end(text, i);
    out.push_back({i, end});
    i = end;
  }
}

template <typename Width>
size_t fit_text_prefix(std::string_view text, float max_width, Width &&width) {
  std::vector<UnitSpan> graphemes;
  split_graphemes(text, graphemes);
  size_t lo = 0;
  size_t hi = graphemes.size();
  while (lo < hi) {
    const size_t mid = lo + (hi - lo + 1) / 2;
    if (width(std::string(text.substr(0, graphemes[mid - 1].end))) <= max_width)
      lo = mid;
    else
      hi = mid - 1;
  }
  return lo == 0 ? 0 : graphemes[lo - 1].end;
}

template <typename Width>
std::string ellipsize_text(std::string_view text, float max_width,
                           Width &&width, std::string_view ellipsis = "...") {
  std::string full(text);
  if (width(full) <= max_width)
    return full;
  const std::string tail(ellipsis);
  const float room = max_width - width(tail);
  if (room <= 0.f)
    return tail;
  return std::string(text.substr(0, fit_text_prefix(text, room, width))) + tail;
}

inline void split_words(std::string_view text, std::vector<UnitSpan> &out) {
  using namespace text_units_detail;
  out.clear();
  size_t i = 0;
  while (i < text.size()) {
    size_t peek = i;
    if (is_space(decode(text, peek))) {
      i = peek;
      continue;
    }
    const size_t begin = i;
    while (i < text.size()) {
      peek = i;
      if (is_space(decode(text, peek)))
        break;
      i = peek;
    }
    out.push_back({begin, i});
  }
}

struct TextUnitCache {
  size_t hash = 0;
  TextUnit unit = TextUnit::Char;
  bool primed = false;
  std::vector<UnitSpan> spans;

  const std::vector<UnitSpan> &get(std::string_view text, TextUnit want) {
    const size_t h = std::hash<std::string_view>{}(text);
    if (!primed || h != hash || want != unit) {
      primed = true;
      hash = h;
      unit = want;
      if (want == TextUnit::Char)
        split_graphemes(text, spans);
      else
        split_words(text, spans);
    }
    return spans;
  }
};

} // namespace ui
} // namespace afterhours
