#pragma once

// Graphemes, UTF-8 validity, prefix fitting and words. Included by
// text_units.h in header-only mode, and by src/lib/ui_text.cpp in
// compiled mode. The decode and classification helpers stayed inline:
// they are a few lines, a hot loop calls them, and translation borrows
// one.

#include "text_units.h"

namespace afterhours {
namespace ui {
namespace text_units_detail {

AH_DEF size_t utf8_unit_length(std::string_view s, size_t i, bool &valid) {
  const unsigned char c = static_cast<unsigned char>(s[i]);
  if (c < 0x80) {
    valid = true;
    return 1;
  }
  size_t len = 0;
  unsigned char lo = 0x80, hi = 0xBF;
  if (c >= 0xC2 && c <= 0xDF)
    len = 2;
  else if (c == 0xE0) {
    len = 3;
    lo = 0xA0;
  } else if ((c >= 0xE1 && c <= 0xEC) || (c >= 0xEE && c <= 0xEF)) {
    len = 3;
  } else if (c == 0xED) {
    len = 3;
    hi = 0x9F;
  } else if (c == 0xF0) {
    len = 4;
    lo = 0x90;
  } else if (c >= 0xF1 && c <= 0xF3) {
    len = 4;
  } else if (c == 0xF4) {
    len = 4;
    hi = 0x8F;
  } else {
    valid = false;
    return 1;
  }
  const size_t avail = std::min(len, s.size() - i);
  if (avail >= 2) {
    const unsigned char b = static_cast<unsigned char>(s[i + 1]);
    if (b < lo || b > hi) {
      valid = false;
      return 1;
    }
  }
  for (size_t k = 2; k < avail; ++k) {
    if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) {
      valid = false;
      return k;
    }
  }
  if (avail < len) {
    valid = false;
    return avail;
  }
  valid = true;
  return len;
}

} // namespace text_units_detail

AH_DEF bool is_valid_utf8(std::string_view text) {
  for (size_t i = 0; i < text.size();) {
    bool valid = false;
    i += text_units_detail::utf8_unit_length(text, i, valid);
    if (!valid)
      return false;
  }
  return true;
}

AH_DEF std::string sanitize_utf8(std::string_view text) {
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

AH_DEF size_t next_grapheme_end(std::string_view text, size_t i) {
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

AH_DEF size_t prev_grapheme_start(std::string_view text, size_t pos) {
  size_t start = 0;
  for (size_t i = 0; i < pos && i < text.size();) {
    start = i;
    i = next_grapheme_end(text, i);
  }
  return start;
}

AH_DEF void split_graphemes(std::string_view text, std::vector<UnitSpan> &out) {
  out.clear();
  for (size_t i = 0; i < text.size();) {
    const size_t end = next_grapheme_end(text, i);
    out.push_back({i, end});
    i = end;
  }
}

namespace text_units_detail {

AH_DEF size_t fit_text_prefix_core(std::string_view text, float max_width,
                                   WidthRef width) {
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

AH_DEF std::string ellipsize_text_core(std::string_view text, float max_width,
                                       WidthRef width,
                                       std::string_view ellipsis) {
  std::string full(text);
  if (width(full) <= max_width)
    return full;
  const std::string tail(ellipsis);
  const float room = max_width - width(tail);
  if (room <= 0.f)
    return tail;
  return std::string(text.substr(0, fit_text_prefix_core(text, room, width))) +
         tail;
}

} // namespace text_units_detail

AH_DEF void split_words(std::string_view text, std::vector<UnitSpan> &out) {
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

} // namespace ui
} // namespace afterhours
