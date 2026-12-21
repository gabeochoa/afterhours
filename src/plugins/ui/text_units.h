#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "../../function_ref.h"

namespace afterhours {
namespace ui {

enum struct TextUnit { Char, Word };

struct UnitSpan {
  size_t begin = 0;
  size_t end = 0;
  size_t size() const { return end - begin; }
};

namespace text_units_detail {

inline uint32_t decode(std::string_view s, size_t &i) {
  const unsigned char c = static_cast<unsigned char>(s[i]);
  uint32_t cp = c;
  size_t len = 1;
  if (c >= 0xF0) { cp = c & 0x07; len = 4; }
  else if (c >= 0xE0) { cp = c & 0x0F; len = 3; }
  else if (c >= 0xC0) { cp = c & 0x1F; len = 2; }
  for (size_t k = 1; k < len && i + k < s.size(); ++k)
    cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
  i = std::min(i + len, s.size()); // truncated tail must not overrun
  return cp;
}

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

// Unit length at s[i]; sets valid (RFC 3629; invalid takes max subpart).
size_t utf8_unit_length(std::string_view s, size_t i, bool &valid);

} // namespace text_units_detail

bool is_valid_utf8(std::string_view text);

// Invalid sequences become U+FFFD (maximal subpart); valid passes through.
std::string sanitize_utf8(std::string_view text);

size_t next_grapheme_end(std::string_view text, size_t i);

size_t prev_grapheme_start(std::string_view text, size_t pos);

void split_graphemes(std::string_view text, std::vector<UnitSpan> &out);

namespace text_units_detail {

// The one copy of each algorithm. A measure lambda is a different type at
// every call site (layout, each renderer, a tooltip), so a template body
// here was code-generated again for each of them; the adapters below keep
// the spellings and hand the callable over borrowed.
using WidthRef = FunctionRef<float(const std::string &)>;

size_t fit_text_prefix_core(std::string_view text, float max_width,
                                   WidthRef width);

std::string ellipsize_text_core(std::string_view text, float max_width,
                                       WidthRef width,
                                       std::string_view ellipsis);

} // namespace text_units_detail

template <typename Width>
size_t fit_text_prefix(std::string_view text, float max_width, Width &&width) {
  return text_units_detail::fit_text_prefix_core(text, max_width, width);
}

template <typename Width>
std::string ellipsize_text(std::string_view text, float max_width,
                           Width &&width, std::string_view ellipsis = "...") {
  return text_units_detail::ellipsize_text_core(text, max_width, width,
                                                ellipsis);
}

void split_words(std::string_view text, std::vector<UnitSpan> &out);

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

#ifndef AH_COMPILED
#include "text_units_impl.h"
#endif
