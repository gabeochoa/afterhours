#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "unicode_text.h"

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
  const unicode::Decoded d = unicode::decode(s, i);
  i += d.length;
  return d.cp;
}

inline bool is_extend(uint32_t cp) { return unicode::is_extend(cp); }
inline bool is_regional(uint32_t cp) { return unicode::is_regional(cp); }
inline bool is_space(uint32_t cp) { return unicode::is_space(cp); }

// Hangul jamo classes, for the syllable rules.
enum class Jamo { None, L, V, T, LV, LVT };
inline Jamo jamo_of(uint32_t cp) {
  if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0xA960 && cp <= 0xA97C))
    return Jamo::L;
  if ((cp >= 0x1160 && cp <= 0x11A7) || (cp >= 0xD7B0 && cp <= 0xD7C6))
    return Jamo::V;
  if ((cp >= 0x11A8 && cp <= 0x11FF) || (cp >= 0xD7CB && cp <= 0xD7FB))
    return Jamo::T;
  if (cp >= 0xAC00 && cp <= 0xD7A3)
    return (cp - 0xAC00) % 28 == 0 ? Jamo::LV : Jamo::LVT;
  return Jamo::None;
}
inline bool jamo_joins(Jamo before, Jamo after) {
  if (before == Jamo::L)
    return after != Jamo::None && after != Jamo::T;
  if (before == Jamo::LV || before == Jamo::V)
    return after == Jamo::V || after == Jamo::T;
  if (before == Jamo::LVT || before == Jamo::T)
    return after == Jamo::T;
  return false;
}
inline bool is_prepend(uint32_t cp) {
  return (cp >= 0x0600 && cp <= 0x0605) || cp == 0x06DD || cp == 0x070F ||
         cp == 0x08E2 || cp == 0x0D4E || cp == 0x110BD || cp == 0x110CD ||
         (cp >= 0x111C0 && cp <= 0x111C5);
}

// Unit length at s[i]; sets valid (RFC 3629; invalid takes max subpart).
inline size_t utf8_unit_length(std::string_view s, size_t i, bool &valid) {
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
  // CRLF is one grapheme, and other controls stand alone: backspace at
  // the start of a line shouldn't eat the line above it.
  if (cp == '\r') {
    if (i < text.size() && text[i] == '\n')
      ++i;
    return i;
  }
  if (cp == '\n' || cp < 0x20 || (cp >= 0x7F && cp <= 0x9F))
    return i;
  bool joined = is_prepend(cp); // the next codepoint belongs to this one
  int regional = is_regional(cp) ? 1 : 0;
  Jamo jamo = jamo_of(cp);
  while (i < text.size()) {
    size_t peek = i;
    const uint32_t next = decode(text, peek);
    if (next == '\r' || next == '\n' || next < 0x20)
      break;
    if (regional == 1 && is_regional(next) && !joined) {
      regional = 2;
      i = peek;
      cp = next;
      continue;
    }
    const Jamo next_jamo = jamo_of(next);
    if (joined || is_extend(next) || next == 0x200D ||
        jamo_joins(jamo, next_jamo)) {
      // A ZWJ and a virama both reach forward: the emoji or consonant
      // after them is part of what the reader sees as one character.
      joined = next == 0x200D || unicode::is_linker(next) || is_prepend(next);
      i = peek;
      cp = next;
      if (next_jamo != Jamo::None)
        jamo = next_jamo;
      regional = is_regional(next) ? regional : 0;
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

// Word segments over whole graphemes, spaces and punctuation included, so
// word motion, double-click selection and per-word animation can't drift
// apart. `identifier` keeps underscores inside a word; `path` keeps every
// non-space together, because a path with a CJK directory in it is still
// one path.
struct WordSegment {
  size_t begin = 0;
  size_t end = 0;
  bool word = false;
};

inline std::vector<WordSegment>
split_word_segments(std::string_view text, bool identifier = false,
                    bool path = false) {
  std::vector<UnitSpan> graphemes;
  split_graphemes(text, graphemes);
  const auto cp_of = [&](size_t i) {
    return unicode::codepoint_at(text, graphemes[i].begin);
  };
  enum class Kind { Space, Ideograph, Hiragana, Katakana, Alnum, Emoji, Other };
  const auto kind_of = [&](uint32_t cp) {
    if (unicode::is_space(cp))
      return Kind::Space;
    if (unicode::is_ideograph(cp))
      return Kind::Ideograph;
    if (unicode::is_hiragana(cp))
      return Kind::Hiragana;
    if (unicode::is_katakana(cp))
      return Kind::Katakana;
    if (unicode::is_letter(cp) || unicode::is_digit(cp) ||
        (identifier && cp == '_'))
      return Kind::Alnum;
    if (unicode::is_emoji(cp))
      return Kind::Emoji;
    return Kind::Other;
  };
  // A connector joins only what it's actually inside: don't, a Catalan middle dot,
  // 3.14, 1,000, 12:30. A trailing full stop stays punctuation.
  const auto connector = [&](size_t i) {
    if (i == 0 || i + 1 >= graphemes.size())
      return false;
    const uint32_t cp = cp_of(i), before = cp_of(i - 1), after = cp_of(i + 1);
    if (cp == '\'' || cp == 0x2019 || cp == 0x00B7 || cp == 0x05F3)
      return unicode::is_letter(before) && unicode::is_letter(after) &&
             !unicode::is_cjk(before) && !unicode::is_cjk(after);
    if (cp == '.' || cp == ',' || cp == ':')
      return unicode::is_digit(before) && unicode::is_digit(after);
    return false;
  };

  std::vector<WordSegment> out;
  for (size_t i = 0; i < graphemes.size();) {
    const Kind kind = kind_of(cp_of(i));
    const size_t begin = graphemes[i].begin;
    size_t j = i + 1;
    if (path && kind != Kind::Space) {
      while (j < graphemes.size() && kind_of(cp_of(j)) != Kind::Space)
        ++j;
    } else if (kind == Kind::Space || kind == Kind::Hiragana ||
               kind == Kind::Katakana) {
      while (j < graphemes.size() && kind_of(cp_of(j)) == kind)
        ++j;
    } else if (kind == Kind::Alnum) {
      while (j < graphemes.size() &&
             (kind_of(cp_of(j)) == Kind::Alnum ||
              (connector(j) && j + 1 < graphemes.size() &&
               kind_of(cp_of(j + 1)) == Kind::Alnum)))
        ++j;
      // The connector test looked one past itself, so a word never ends
      // on one.
    }
    // Ideographs, emoji and punctuation stand alone: without a dictionary
    // one ideograph is the honest word stop, and it's where Alt+arrow
    // should land in a Chinese sentence.
    out.push_back({begin, graphemes[j - 1].end,
                   path ? kind != Kind::Space
                        : kind != Kind::Space && kind != Kind::Other});
    i = j;
  }
  return out;
}

inline void split_words(std::string_view text, std::vector<UnitSpan> &out) {
  out.clear();
  // Animation units keep their punctuation: "Hello," staggers as one
  // word, and an opening bracket rides with the word it opens.
  size_t pending = std::string_view::npos;
  for (const WordSegment &seg : split_word_segments(text)) {
    if (!seg.word && seg.begin < seg.end &&
        unicode::is_space(unicode::codepoint_at(text, seg.begin))) {
      if (pending != std::string_view::npos)
        out.push_back({pending, seg.begin});
      pending = std::string_view::npos;
      continue;
    }
    if (seg.word) {
      out.push_back({pending == std::string_view::npos ? seg.begin : pending,
                     seg.end});
      pending = std::string_view::npos;
    } else if (!out.empty() && out.back().end == seg.begin) {
      out.back().end = seg.end;
    } else if (pending == std::string_view::npos) {
      pending = seg.begin;
    }
  }
  if (pending != std::string_view::npos)
    out.push_back({pending, text.size()});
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
