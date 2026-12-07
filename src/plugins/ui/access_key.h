#pragma once

// Alt-style access keys (mnemonics): a single '&' in a label marks the next
// grapheme as the access key -- "&File" displays "File" with the F
// underlined, and in a menu Alt+F chooses that row (see menu_list).
//
// Parsing rules:
//   - Only the first marker counts; later '&'s stay literal ("A&B&C" ->
//     "AB&C", B marked).
//   - "&&" is an escaped literal '&' and marks nothing. A label that meant
//     a literal ampersand before access keys existed must double it:
//     "R&D" now displays "RD" with Alt+D, "R&&D" displays "R&D".
//   - A trailing '&', an '&' before whitespace or a control character
//     ("Fish & Chips" keeps its ampersand), an '&' before a lone
//     combining mark, and an '&' before invalid UTF-8 are literal.
//   - The marked unit is a whole grapheme cluster (text_units.h), never a
//     single byte: "&Éditer" marks É, "&e\u0301diter" marks e + combining
//     acute, "&ファイル" marks フ. underline_index is the grapheme's byte
//     offset in `display` and underline_length its byte length. Underline
//     drawing validates both against the text actually drawn (see
//     access_underline_span), so a stale index can never throw or underline
//     half a glyph.
//
// Activation scope: Alt+key activation exists only in menu_list rows (and
// the menus built on it: context_menu, dropdown_menu). Putting an access
// label on any other widget (ComponentConfig::with_access_label) draws the
// underline only as a visual hint; Alt+key does not press that widget.
// See with_access_label in component_config.h.
//
// Key mapping: key_code_for_access_key maps the marked grapheme to a
// physical key code for ASCII letters/digits, and folds accented Latin
// letters to their base letter (É -> E, ñ -> N, e + combining acute -> E)
// so common European mnemonics still activate. Graphemes with no such
// mapping (CJK, Cyrillic, Greek, emoji, punctuation) underline but do not
// activate: they return 0, because Alt+key has no layout-independent
// physical key for them.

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
  // Byte offset of the marked grapheme in `display`; -1 = none.
  int underline_index = -1;
  // Byte length of the marked grapheme; 0 = none.
  int underline_length = 0;
  // The marked grapheme itself (UTF-8; may be several bytes, e.g. "É").
  std::string key;
  bool has_access = false;
};

namespace access_key_detail {

// The codepoint a marked grapheme starts with, or 0 for an empty view.
inline uint32_t first_codepoint(std::string_view grapheme) {
  if (grapheme.empty())
    return 0;
  size_t i = 0;
  return text_units_detail::decode(grapheme, i);
}

// A grapheme can be a mnemonic only if it is valid UTF-8, is not a control
// character (a marked newline could never be drawn or pressed), is not
// whitespace (Alt+Space belongs to the OS, and marking the space in
// "Fish & Chips" would eat the ampersand for an invisible underline),
// and does not start with a lone combining mark / ZWJ (zero-width on its
// own).
inline bool is_mnemonic_grapheme(std::string_view grapheme) {
  if (grapheme.empty() || !is_valid_utf8(grapheme))
    return false;
  const uint32_t cp = first_codepoint(grapheme);
  if (cp < 0x20 || cp == 0x7F || text_units_detail::is_space(cp))
    return false;
  return !text_units_detail::is_extend(cp);
}

// Accented Latin letter -> base ASCII letter, 0 when there is no fold.
// Covers Latin-1 Supplement and Latin Extended-A; multi-letter folds
// (Æ -> AE) collapse to the first letter, the best a single key can do.
inline char fold_latin_to_ascii(uint32_t cp) {
  if (cp >= 'A' && cp <= 'Z')
    return static_cast<char>(cp);
  if (cp >= 'a' && cp <= 'z')
    return static_cast<char>(cp - 'a' + 'A');
  if (cp >= 0x00C0 && cp <= 0x00C5)
    return 'A'; // À-Å
  if (cp >= 0x00E0 && cp <= 0x00E5)
    return 'A'; // à-å
  if (cp == 0x00C6 || cp == 0x00E6)
    return 'A'; // Ææ
  if (cp == 0x00C7 || cp == 0x00E7)
    return 'C'; // Çç
  if (cp >= 0x00C8 && cp <= 0x00CB)
    return 'E'; // È-Ë
  if (cp >= 0x00E8 && cp <= 0x00EB)
    return 'E'; // è-ë
  if (cp >= 0x00CC && cp <= 0x00CF)
    return 'I'; // Ì-Ï
  if (cp >= 0x00EC && cp <= 0x00EF)
    return 'I'; // ì-ï
  if (cp == 0x00D0 || cp == 0x00F0)
    return 'D'; // Ðð
  if (cp == 0x00D1 || cp == 0x00F1)
    return 'N'; // Ññ
  if ((cp >= 0x00D2 && cp <= 0x00D6) || cp == 0x00D8)
    return 'O'; // Ò-Ö Ø
  if ((cp >= 0x00F2 && cp <= 0x00F6) || cp == 0x00F8)
    return 'O'; // ò-ö ø
  if (cp >= 0x00D9 && cp <= 0x00DC)
    return 'U'; // Ù-Ü
  if (cp >= 0x00F9 && cp <= 0x00FC)
    return 'U'; // ù-ü
  if (cp == 0x00DD || cp == 0x00FD || cp == 0x00FF)
    return 'Y'; // Ýýÿ
  if (cp == 0x00DE || cp == 0x00FE)
    return 'T'; // Þþ
  if (cp == 0x00DF)
    return 'S'; // ß

  // Latin Extended-A: each base letter's forms are contiguous.
  if (cp >= 0x0100 && cp <= 0x0105)
    return 'A'; // Ā-Ą
  if (cp >= 0x0106 && cp <= 0x010D)
    return 'C'; // Ć-Č
  if (cp >= 0x010E && cp <= 0x0111)
    return 'D'; // Ď-Đ
  if (cp >= 0x0112 && cp <= 0x011B)
    return 'E'; // Ē-Ě
  if (cp >= 0x011C && cp <= 0x0123)
    return 'G'; // Ĝ-Ģ
  if (cp >= 0x0124 && cp <= 0x0127)
    return 'H'; // Ĥ-Ħ
  if (cp >= 0x0128 && cp <= 0x0131)
    return 'I'; // Ĩ-ı
  if (cp >= 0x0132 && cp <= 0x0133)
    return 'I'; // Ĳĳ
  if (cp >= 0x0134 && cp <= 0x0135)
    return 'J'; // Ĵĵ
  if (cp >= 0x0136 && cp <= 0x0138)
    return 'K'; // Ķ-ĸ
  if (cp >= 0x0139 && cp <= 0x0142)
    return 'L'; // Ĺ-Ł
  if (cp >= 0x0143 && cp <= 0x014B)
    return 'N'; // Ń-Ŋ
  if (cp >= 0x014C && cp <= 0x0151)
    return 'O'; // Ō-Ő
  if (cp >= 0x0152 && cp <= 0x0153)
    return 'O'; // Œœ
  if (cp >= 0x0154 && cp <= 0x0159)
    return 'R'; // Ŕ-Ř
  if (cp >= 0x015A && cp <= 0x0161)
    return 'S'; // Ś-Š
  if (cp >= 0x0162 && cp <= 0x0167)
    return 'T'; // Ţ-Ŧ
  if (cp >= 0x0168 && cp <= 0x0173)
    return 'U'; // Ũ-Ų
  if (cp >= 0x0174 && cp <= 0x0175)
    return 'W'; // Ŵŵ
  if (cp >= 0x0176 && cp <= 0x0178)
    return 'Y'; // Ŷ-Ÿ
  if (cp >= 0x0179 && cp <= 0x017E)
    return 'Z'; // Ź-Ž
  if (cp == 0x017F)
    return 'S'; // ſ
  return 0;
}

} // namespace access_key_detail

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
      // Only the first marker counts; a later '&' is literal text and the
      // grapheme after it is copied by the next loop iterations.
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

// Physical key code for a marked grapheme (see the header comment for the
// folding rules); 0 when Alt+key cannot press it.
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

// The grapheme an underline index/length pair names in `text`, or nullopt
// when the pair does not name one: index out of range, or a positive
// length that does not exactly cover the grapheme at the index (the text
// changed under a stale pair). Renderers draw only a returned span, so a
// stale pair degrades to "no underline" instead of a substr throw or a
// line under half a glyph. A length of 0 means "derive it": the span is
// the grapheme containing the index. An index inside a grapheme (never
// produced by parse_access_key, possible after a text rewrite) snaps to
// that grapheme.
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

} // namespace ui
} // namespace afterhours
