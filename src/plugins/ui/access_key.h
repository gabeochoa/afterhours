#pragma once

// First '&' marks whole grapheme; && literal, trailing/space/control/lone-mark/invalid literal.
// Menu rows only activate; other widgets underline only.
// Accented Latin folds base; unmapped graphemes return key 0.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "../../core/key_codes.h"
#include "text_units.h"

namespace afterhours {
namespace ui {

struct ParsedAccessKey {
  std::string display;
  int underline_index = -1;
  int underline_length = 0;
  std::string key;
  bool has_access = false;
};

namespace access_key_detail {

inline uint32_t first_codepoint(std::string_view grapheme) {
  if (grapheme.empty())
    return 0;
  size_t i = 0;
  return text_units_detail::decode(grapheme, i);
}

// Alt+Space is OS; lone mark/ZWJ zero-width.
inline bool is_mnemonic_grapheme(std::string_view grapheme) {
  if (grapheme.empty() || !is_valid_utf8(grapheme))
    return false;
  const uint32_t cp = first_codepoint(grapheme);
  if (cp < 0x20 || cp == 0x7F || text_units_detail::is_space(cp))
    return false;
  return !text_units_detail::is_extend(cp);
}

// Latin-1 + Extended-A; multi-letter folds take first letter.
inline char fold_latin_to_ascii(uint32_t cp) {
  if (cp >= 'A' && cp <= 'Z')
    return static_cast<char>(cp);
  if (cp >= 'a' && cp <= 'z')
    return static_cast<char>(cp - 'a' + 'A');
  struct Range {
    uint32_t lo, hi;
    char base;
  };
  static constexpr Range ranges[] = {
      {0xC0, 0xC6, 'A'}, {0xE0, 0xE6, 'A'}, {0xC7, 0xC7, 'C'},
      {0xE7, 0xE7, 'C'}, {0xC8, 0xCB, 'E'}, {0xE8, 0xEB, 'E'},
      {0xCC, 0xCF, 'I'}, {0xEC, 0xEF, 'I'}, {0xD0, 0xD0, 'D'},
      {0xF0, 0xF0, 'D'}, {0xD1, 0xD1, 'N'}, {0xF1, 0xF1, 'N'},
      {0xD2, 0xD6, 'O'}, {0xD8, 0xD8, 'O'}, {0xF2, 0xF6, 'O'},
      {0xF8, 0xF8, 'O'}, {0xD9, 0xDC, 'U'}, {0xF9, 0xFC, 'U'},
      {0xDD, 0xDD, 'Y'}, {0xFD, 0xFD, 'Y'}, {0xFF, 0xFF, 'Y'},
      {0xDE, 0xDE, 'T'}, {0xFE, 0xFE, 'T'}, {0xDF, 0xDF, 'S'},
      {0x100, 0x105, 'A'}, {0x106, 0x10D, 'C'}, {0x10E, 0x111, 'D'},
      {0x112, 0x11B, 'E'}, {0x11C, 0x123, 'G'}, {0x124, 0x127, 'H'},
      {0x128, 0x133, 'I'}, {0x134, 0x135, 'J'}, {0x136, 0x138, 'K'},
      {0x139, 0x142, 'L'}, {0x143, 0x14B, 'N'}, {0x14C, 0x153, 'O'},
      {0x154, 0x159, 'R'}, {0x15A, 0x161, 'S'}, {0x162, 0x167, 'T'},
      {0x168, 0x173, 'U'}, {0x174, 0x175, 'W'}, {0x176, 0x178, 'Y'},
      {0x179, 0x17E, 'Z'}, {0x17F, 0x17F, 'S'}};
  for (const auto &r : ranges)
    if (cp >= r.lo && cp <= r.hi)
      return r.base;
  return 0;
}

}

inline ParsedAccessKey parse_access_key(const std::string &label) {
  ParsedAccessKey out;
  const std::string_view text(label);
  for (size_t i = 0; i < label.size();) {
    const char c = label[i];
    if (c != '&' || i + 1 >= label.size()) {
      out.display += c;
      i++;
      continue;
    }
    const char next = label[i + 1];
    if (next == '&') {
      out.display += '&';
      i += 2;
      continue;
    }
    if (out.has_access) {
      out.display += '&';
      i++;
      continue;
    }
    const size_t end = next_grapheme_end(text, i + 1);
    const std::string_view grapheme = text.substr(i + 1, end - (i + 1));
    if (!access_key_detail::is_mnemonic_grapheme(grapheme)) {
      out.display += '&';
      i++;
      continue;
    }
    out.has_access = true;
    out.key = std::string(grapheme);
    out.underline_index = static_cast<int>(out.display.size());
    out.underline_length = static_cast<int>(grapheme.size());
    out.display += grapheme;
    i = end;
  }
  return out;
}

inline int key_code_for_access_key(std::string_view grapheme) {
  const uint32_t cp = access_key_detail::first_codepoint(grapheme);
  if (cp >= '0' && cp <= '9')
    return keys::ZERO + static_cast<int>(cp - '0');
  const char base = access_key_detail::fold_latin_to_ascii(cp);
  if (base != 0)
    return keys::A + (base - 'A');
  return 0;
}

inline int key_code_for_access_char(char c) {
  if (static_cast<unsigned char>(c) >= 0x80)
    return 0; // a lone byte of a multibyte grapheme is not a key
  const char one[1] = {c};
  return key_code_for_access_key(std::string_view(one, 1));
}

struct AccessUnderlineSpan {
  size_t begin = 0;
  size_t end = 0; // one past the marked grapheme
};

// Stale/out-of-range nullopt. Length 0 derives containing grapheme.
inline std::optional<AccessUnderlineSpan>
access_underline_span(std::string_view text, int underline_index,
                      int underline_length = 0) {
  if (underline_index < 0 ||
      static_cast<size_t>(underline_index) >= text.size())
    return std::nullopt;
  const size_t index = static_cast<size_t>(underline_index);
  for (size_t i = 0; i < text.size();) {
    const size_t end = next_grapheme_end(text, i);
    if (index >= i && index < end) {
      if (underline_length > 0 &&
          (index != i ||
           index + static_cast<size_t>(underline_length) != end))
        return std::nullopt;
      return AccessUnderlineSpan{i, end};
    }
    i = end;
  }
  return std::nullopt;
}

}
}
