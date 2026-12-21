#pragma once

// Arabic letters join, and a font atlas only knows how to draw codepoints in
// a row. This turns logical text into presentation forms in visual order:
// the form each letter takes depends on its neighbours, then each Arabic
// word reverses, then the words of an RTL paragraph reverse too.
//
// It isn't the Unicode bidi algorithm. Numbers and Latin words inside an
// Arabic sentence keep their own order and move as words, which covers game
// copy; nested embeddings and explicit controls don't get interpreted.
// Diacritics ride with the letter before them.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "ui_core_components.h"

namespace afterhours {
namespace ui {

namespace arabic_detail {

// One codepoint, and how many bytes it took. Permissive on purpose and
// unchanged: a lead byte says the length, continuation bytes are masked
// rather than checked, and a sequence cut off by the end of the string is
// what its bytes made. Text that reached a label has been sanitised already,
// and being stricter here would only make this disagree with the shaping
// below about the same string.
inline uint32_t decode_one(std::string_view s, size_t i, size_t &len) {
  const unsigned char c = static_cast<unsigned char>(s[i]);
  uint32_t cp = c;
  len = 1;
  if (c >= 0xF0) { cp = c & 7; len = 4; }
  else if (c >= 0xE0) { cp = c & 15; len = 3; }
  else if (c >= 0xC0) { cp = c & 31; len = 2; }
  for (size_t k = 1; k < len && i + k < s.size(); ++k)
    cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
  return cp;
}

inline std::vector<uint32_t> decode(std::string_view s) {
  std::vector<uint32_t> out;
  for (size_t i = 0; i < s.size();) {
    size_t len = 1;
    out.push_back(decode_one(s, i, len));
    i += len;
  }
  return out;
}

inline void encode(std::string &out, uint32_t cp) {
  if (cp < 0x80) out += static_cast<char>(cp);
  else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

inline bool is_arabic(uint32_t cp) {
  return (cp >= 0x0600 && cp <= 0x06FF) || (cp >= 0x0750 && cp <= 0x077F) ||
         (cp >= 0xFB50 && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFF);
}
inline bool is_mark(uint32_t cp) {
  return (cp >= 0x064B && cp <= 0x065F) || cp == 0x0670 ||
         (cp >= 0x06D6 && cp <= 0x06DC);
}

// Isolated, final, initial, medial. 0 where a letter doesn't take the form.
struct Forms { uint32_t iso, fin, ini, med; };
inline Forms forms(uint32_t cp) {
  switch (cp) {
  case 0x0621: return {0xFE80,0,0,0};
  case 0x0622: return {0xFE81,0xFE82,0,0};
  case 0x0623: return {0xFE83,0xFE84,0,0};
  case 0x0624: return {0xFE85,0xFE86,0,0};
  case 0x0625: return {0xFE87,0xFE88,0,0};
  case 0x0626: return {0xFE89,0xFE8A,0xFE8B,0xFE8C};
  case 0x0627: return {0xFE8D,0xFE8E,0,0};
  case 0x0628: return {0xFE8F,0xFE90,0xFE91,0xFE92};
  case 0x0629: return {0xFE93,0xFE94,0,0};
  case 0x062A: return {0xFE95,0xFE96,0xFE97,0xFE98};
  case 0x062B: return {0xFE99,0xFE9A,0xFE9B,0xFE9C};
  case 0x062C: return {0xFE9D,0xFE9E,0xFE9F,0xFEA0};
  case 0x062D: return {0xFEA1,0xFEA2,0xFEA3,0xFEA4};
  case 0x062E: return {0xFEA5,0xFEA6,0xFEA7,0xFEA8};
  case 0x062F: return {0xFEA9,0xFEAA,0,0};
  case 0x0630: return {0xFEAB,0xFEAC,0,0};
  case 0x0631: return {0xFEAD,0xFEAE,0,0};
  case 0x0632: return {0xFEAF,0xFEB0,0,0};
  case 0x0633: return {0xFEB1,0xFEB2,0xFEB3,0xFEB4};
  case 0x0634: return {0xFEB5,0xFEB6,0xFEB7,0xFEB8};
  case 0x0635: return {0xFEB9,0xFEBA,0xFEBB,0xFEBC};
  case 0x0636: return {0xFEBD,0xFEBE,0xFEBF,0xFEC0};
  case 0x0637: return {0xFEC1,0xFEC2,0xFEC3,0xFEC4};
  case 0x0638: return {0xFEC5,0xFEC6,0xFEC7,0xFEC8};
  case 0x0639: return {0xFEC9,0xFECA,0xFECB,0xFECC};
  case 0x063A: return {0xFECD,0xFECE,0xFECF,0xFED0};
  case 0x0641: return {0xFED1,0xFED2,0xFED3,0xFED4};
  case 0x0642: return {0xFED5,0xFED6,0xFED7,0xFED8};
  case 0x0643: return {0xFED9,0xFEDA,0xFEDB,0xFEDC};
  case 0x0644: return {0xFEDD,0xFEDE,0xFEDF,0xFEE0};
  case 0x0645: return {0xFEE1,0xFEE2,0xFEE3,0xFEE4};
  case 0x0646: return {0xFEE5,0xFEE6,0xFEE7,0xFEE8};
  case 0x0647: return {0xFEE9,0xFEEA,0xFEEB,0xFEEC};
  case 0x0648: return {0xFEED,0xFEEE,0,0};
  case 0x0649: return {0xFEEF,0xFEF0,0xFBE8,0xFBE9};
  case 0x064A: return {0xFEF1,0xFEF2,0xFEF3,0xFEF4};
  case 0x0671: return {0xFB50,0xFB51,0,0};
  case 0x0679: return {0xFB66,0xFB67,0xFB68,0xFB69};
  case 0x0686: return {0xFB7A,0xFB7B,0xFB7C,0xFB7D};
  case 0x0698: return {0xFB8A,0xFB8B,0,0};
  case 0x06A9: return {0xFB8E,0xFB8F,0xFB90,0xFB91};
  case 0x06AF: return {0xFB92,0xFB93,0xFB94,0xFB95};
  case 0x06BE: return {0xFBAA,0xFBAB,0xFBAC,0xFBAD};
  case 0x06C1: return {0xFBA6,0xFBA7,0xFBA8,0xFBA9};
  case 0x06CC: return {0xFBFC,0xFBFD,0xFBFE,0xFBFF};
  case 0x06D2: return {0xFBAE,0xFBAF,0,0};
  default: return {0,0,0,0};
  }
}

// One word, logical order in, visual order out.
inline std::vector<uint32_t> shape_word(const std::vector<uint32_t> &in) {
  // Letters with their marks attached.
  std::vector<std::vector<uint32_t>> letters;
  for (uint32_t cp : in)
    if (is_mark(cp) && !letters.empty()) letters.back().push_back(cp);
    else letters.push_back({cp});
  const auto joins_forward = [&](size_t i) { // to the next letter
    return i < letters.size() && forms(letters[i][0]).ini != 0;
  };
  const auto joins_back = [&](size_t i) {
    return i < letters.size() && forms(letters[i][0]).fin != 0;
  };
  std::vector<std::vector<uint32_t>> shaped;
  for (size_t i = 0; i < letters.size(); ++i) {
    const Forms f = forms(letters[i][0]);
    if (!f.iso) { shaped.push_back(letters[i]); continue; }
    // Lam-alef is mandatory, not a nicety: unligatured it reads as a typo.
    if (letters[i][0] == 0x0644 && i + 1 < letters.size() &&
        (letters[i + 1][0] >= 0x0622 && letters[i + 1][0] <= 0x0627)) {
      const bool back = i > 0 && joins_forward(i - 1);
      uint32_t lig = 0xFEFB;
      switch (letters[i + 1][0]) {
      case 0x0622: lig = 0xFEF5; break;
      case 0x0623: lig = 0xFEF7; break;
      case 0x0625: lig = 0xFEF9; break;
      default: break;
      }
      shaped.push_back({lig + (back ? 1 : 0)});
      i++;
      continue;
    }
    const bool back = i > 0 && joins_forward(i - 1) && joins_back(i);
    const bool fwd = joins_forward(i) && i + 1 < letters.size() && joins_back(i + 1);
    uint32_t cp = f.iso;
    if (back && fwd && f.med) cp = f.med;
    else if (back && f.fin) cp = f.fin;
    else if (fwd && f.ini) cp = f.ini;
    auto letter = letters[i];
    letter[0] = cp;
    shaped.push_back(std::move(letter));
  }
  std::vector<uint32_t> out;
  for (auto it = shaped.rbegin(); it != shaped.rend(); ++it)
    out.insert(out.end(), it->begin(), it->end());
  return out;
}

} // namespace arabic_detail

// Asked of every label every frame, so it decodes in place. It used to
// range-for over decode(), which is a fresh vector of codepoints to learn
// that a sidebar row is not Arabic. Bytes under 0xC0 are one codepoint each
// and none of them is Arabic, so ordinary text is a byte scan and only a
// lead byte is worth decoding -- through the same decode_one the shaping
// uses, so an overlong or truncated sequence answers here what it answered
// when this built the vector.
inline bool contains_arabic(std::string_view text) {
  for (size_t i = 0; i < text.size();) {
    if (static_cast<unsigned char>(text[i]) < 0xC0) {
      i++;
      continue;
    }
    size_t len = 1;
    if (arabic_detail::is_arabic(arabic_detail::decode_one(text, i, len)))
      return true;
    i += len;
  }
  return false;
}

// Visual order for one paragraph of plain text.
inline std::string shape_arabic(std::string_view text) {
  if (!contains_arabic(text))
    return std::string(text);
  const auto cps = arabic_detail::decode(text);
  std::vector<std::vector<uint32_t>> words;
  std::vector<uint32_t> word;
  const auto flush = [&] {
    if (!word.empty()) { words.push_back(word); word.clear(); }
  };
  for (uint32_t cp : cps)
    if (cp == ' ' || cp == '\n') { flush(); words.push_back({cp}); }
    else word.push_back(cp);
  flush();
  std::string out;
  for (auto it = words.rbegin(); it != words.rend(); ++it) {
    bool arabic = false;
    for (uint32_t cp : *it) arabic |= arabic_detail::is_arabic(cp);
    const auto visual = arabic ? arabic_detail::shape_word(*it) : *it;
    for (uint32_t cp : visual) arabic_detail::encode(out, cp);
  }
  return out;
}

// The same for runs, where an inline object is a word of its own. That's
// what puts the watermelon on the correct side of an Arabic sentence
// without the translator doing anything special.
inline std::vector<TextSpan> shape_spans(const std::vector<TextSpan> &spans) {
  bool any = false;
  for (const auto &s : spans) any |= !s.object && contains_arabic(s.text);
  if (!any)
    return spans;
  std::vector<TextSpan> words;
  for (const auto &span : spans) {
    if (span.object) { words.push_back(span); continue; }
    std::string word;
    const auto flush = [&] {
      if (!word.empty()) {
        auto w = span; w.text = word; words.push_back(w); word.clear();
      }
    };
    for (char c : span.text)
      if (c == ' ' || c == '\n') {
        flush();
        auto w = span; w.text = std::string(1, c); words.push_back(w);
      } else word += c;
    flush();
  }
  std::vector<TextSpan> out;
  for (auto it = words.rbegin(); it != words.rend(); ++it) {
    auto w = *it;
    if (!w.object)
      w.text = contains_arabic(w.text) ? shape_arabic(w.text) : w.text;
    out.push_back(std::move(w));
  }
  return out;
}

} // namespace ui
} // namespace afterhours
