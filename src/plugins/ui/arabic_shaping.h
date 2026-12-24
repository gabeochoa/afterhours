#pragma once

// Arabic letters join, and a font atlas only knows how to draw codepoints in
// a row. This picks the form each letter takes from its neighbours, with
// lam-alef ligated and diacritics riding on their letter.
//
// Shaping is all this header does now. It used to reverse words too, which
// put "tonight" at the left of "Deploy مرحبا بالعالم tonight" and left
// Hebrew reading backwards, because one Arabic word was enough to turn a
// whole label around. Order belongs to bidi.h, which is included at the
// bottom of this file so shape_arabic and shape_spans are still spelled
// here for the apps that already call them.

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "ui_core_components.h"

namespace afterhours {
namespace ui {

namespace arabic_detail {

inline std::vector<uint32_t> decode(std::string_view s) {
  std::vector<uint32_t> out;
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    uint32_t cp = c;
    size_t len = 1;
    if (c >= 0xF0) { cp = c & 7; len = 4; }
    else if (c >= 0xE0) { cp = c & 15; len = 3; }
    else if (c >= 0xC0) { cp = c & 31; len = 2; }
    for (size_t k = 1; k < len && i + k < s.size(); ++k)
      cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    out.push_back(cp);
    i += len;
  }
  return out;
}

struct Decoded {
  uint32_t cp = 0;
  size_t begin = 0;
  size_t end = 0;
};

// Same forgiving decode as above, keeping the byte range each codepoint came
// from. Malformed UTF-8 still yields one item per lead byte run rather than
// an error, because a label holding half a character should draw something
// instead of taking the frame down.
// One codepoint at `i`, which moves past it. Direction checks run on every
// label every frame, so they don't get to allocate a vector to find out a
// sentence is English.
inline Decoded decode_one(std::string_view s, size_t &i, size_t base = 0) {
  const unsigned char c = static_cast<unsigned char>(s[i]);
  uint32_t cp = c;
  size_t len = 1;
  if (c >= 0xF0) { cp = c & 7; len = 4; }
  else if (c >= 0xE0) { cp = c & 15; len = 3; }
  else if (c >= 0xC0) { cp = c & 31; len = 2; }
  len = std::min(len, s.size() - i);
  for (size_t k = 1; k < len; ++k)
    cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
  Decoded out{cp, base + i, base + i + len};
  i += len;
  return out;
}

inline std::vector<Decoded> decode_with_offsets(std::string_view s,
                                                size_t base = 0) {
  std::vector<Decoded> out;
  for (size_t i = 0; i < s.size();)
    out.push_back(decode_one(s, i, base));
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

// The glyph each base codepoint becomes, in logical order.
//
// `bases` holds one codepoint per cluster, marks already attached to the
// cluster before them by the caller. An entry says which cluster it starts
// at and how many it ate, since lam-alef is one glyph for two letters and a
// caret still has to know that the glyph covers both. Anything without
// presentation forms comes back as itself, and a space or a full stop in
// the sequence breaks joining on its own because it has no initial or
// final form to join with.
struct ShapedBase {
  size_t index = 0;
  size_t consumed = 1;
  uint32_t cp = 0;
};

inline std::vector<ShapedBase> shape_bases(const std::vector<uint32_t> &bases) {
  const auto joins_forward = [&](size_t i) {
    return i < bases.size() && forms(bases[i]).ini != 0;
  };
  const auto joins_back = [&](size_t i) {
    return i < bases.size() && forms(bases[i]).fin != 0;
  };
  std::vector<ShapedBase> out;
  out.reserve(bases.size());
  for (size_t i = 0; i < bases.size(); ++i) {
    const Forms f = forms(bases[i]);
    if (!f.iso) {
      out.push_back({i, 1, bases[i]});
      continue;
    }
    // Lam-alef is mandatory, not a nicety: unligatured it reads as a typo.
    if (bases[i] == 0x0644 && i + 1 < bases.size() &&
        (bases[i + 1] >= 0x0622 && bases[i + 1] <= 0x0627)) {
      const bool back = i > 0 && joins_forward(i - 1);
      uint32_t lig = 0xFEFB;
      switch (bases[i + 1]) {
      case 0x0622: lig = 0xFEF5; break;
      case 0x0623: lig = 0xFEF7; break;
      case 0x0625: lig = 0xFEF9; break;
      default: break;
      }
      out.push_back({i, 2, lig + (back ? 1 : 0)});
      i++;
      continue;
    }
    const bool back = i > 0 && joins_forward(i - 1) && joins_back(i);
    const bool fwd = joins_forward(i) && i + 1 < bases.size() && joins_back(i + 1);
    uint32_t cp = f.iso;
    if (back && fwd && f.med) cp = f.med;
    else if (back && f.fin) cp = f.fin;
    else if (fwd && f.ini) cp = f.ini;
    out.push_back({i, 1, cp});
  }
  return out;
}

inline bool has_arabic(std::string_view text) {
  // ASCII is the common case and measurement asks this on every candidate
  // line, so don't decode a string that can't hold Arabic.
  bool any_high = false;
  for (unsigned char c : text)
    any_high |= c >= 0x80;
  if (!any_high)
    return false;
  for (size_t i = 0; i < text.size();)
    if (is_arabic(decode_one(text, i).cp))
      return true;
  return false;
}

// Presentation forms, still in logical order. Measurement wants this: the
// width of a line doesn't depend on which end you start reading it from,
// but it does depend on whether lam and alef drew as one glyph or two.
// Applying it to text that's already shaped changes nothing, since a
// presentation form has no forms of its own.
inline std::string shaped_logical(std::string_view text) {
  if (!has_arabic(text))
    return std::string(text);
  std::vector<std::vector<uint32_t>> clusters;
  for (uint32_t cp : decode(text))
    if (is_mark(cp) && !clusters.empty()) clusters.back().push_back(cp);
    else clusters.push_back({cp});
  std::vector<uint32_t> bases;
  bases.reserve(clusters.size());
  for (const auto &c : clusters)
    bases.push_back(c[0]);
  std::string out;
  for (const ShapedBase &shaped : shape_bases(bases)) {
    encode(out, shaped.cp);
    for (size_t k = 0; k < shaped.consumed; ++k)
      for (size_t m = 1; m < clusters[shaped.index + k].size(); ++m)
        encode(out, clusters[shaped.index + k][m]);
  }
  return out;
}

} // namespace arabic_detail

inline bool contains_arabic(std::string_view text) {
  return arabic_detail::has_arabic(text);
}

// The codepoints `text` will draw as, before anything decides their order.
inline std::string shape_arabic_logical(std::string_view text) {
  return arabic_detail::shaped_logical(text);
}

} // namespace ui
} // namespace afterhours

// shape_arabic and shape_spans live there now, because both of them are
// questions about order as much as about glyphs.
#include "bidi.h"
