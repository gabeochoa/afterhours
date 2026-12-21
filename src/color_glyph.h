#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "font_coverage.h"

namespace afterhours::color_glyph {

// Colour glyphs -- emoji, in practice -- beside the outline faces.
//
// An outline face is a coverage mask tinted with one text colour, so it
// has nowhere to put colour, and the loaders here know no colour table
// (sbix, CBDT, COLR) and no face inside a collection, which is the shape
// the macOS colour-emoji face ships in. Rather than grow a colour-font
// reader per table, a provider rasterises one cluster on demand and the
// backend keeps the result in an RGBA atlas beside the R8 one. On macOS
// the provider is the system itself (CoreText, installed by the sokol
// implementation unit), so ZWJ sequences, skin tones, flags and whatever
// Unicode adds next year draw the way every other app on the machine
// draws them, with no font to bundle. Another platform, or a game with
// its own art, installs its own with set_provider(); with no provider
// the replacement glyph behaves exactly as it did before.
//
// This header is the backend-agnostic half: which clusters are colour
// clusters, the provider seam, and the CPU side of the atlas. The GPU
// pages and the quads are the backend's, because only it knows when a
// texture may be updated.
//
// Shaping stays narrow on purpose. A cluster is what the replacement
// path already folded into one box -- a base, its presentation selector
// and skin tone, a flag pair, a tag flag, a keycap, and a ZWJ chain of
// those -- and the provider shapes inside the cluster. Nothing here is
// general OpenType shaping, and kerning across a colour cluster is lost,
// because there is no kern pair between two faces to lose it from.

// One cluster, rasterised. Pixels are straight (not premultiplied) RGBA,
// top row first, with a transparent border so bilinear filtering does
// not pull a neighbour in. left and top place the image against the pen
// on the baseline: left is to the right of the pen, top is below the
// baseline and so negative for anything that sits on the line. advance
// is the colour face's own, which is the whole point: measurement, caret
// and selection maths read it rather than a replacement glyph's.
struct Raster {
  int width = 0;
  int height = 0;
  float advance = 0.f;
  float left = 0.f;
  float top = 0.f;
  std::vector<std::uint8_t> rgba;
};

// Asked for one cluster at an em size in device pixels. Em, not the
// backend's font size: a font size here is an ascender-to-descender
// pixel height (see font_coverage::font_size_per_point), and a provider
// handed that number as points would draw every emoji a fifth too big.
// nullopt means "I cannot draw this" and the cluster falls back to the
// outline path, replacement glyph and all.
using Provider =
    std::function<std::optional<Raster>(std::string_view, float)>;

struct Segment {
  std::size_t begin = 0;
  std::size_t end = 0;
  bool colour = false;
};

namespace detail {

inline bool in(std::uint32_t cp, std::uint32_t lo, std::uint32_t hi) {
  return cp >= lo && cp <= hi;
}

// Emoji_Presentation, coarsened to ranges. A codepoint this lets through
// that the system has no glyph for is refused by the provider and falls
// back, so the cost of a coarse range is one refused lookup, where the
// cost of a missing one is a box in somebody's message. Text-presentation
// defaults are deliberately absent: a snowman or a heart without U+FE0F
// is text, and the loaded faces (or the replacement) own it.
inline bool emoji_presentation(std::uint32_t cp) {
  static constexpr std::pair<std::uint32_t, std::uint32_t> ranges[] = {
      {0x231A, 0x231B}, {0x23E9, 0x23EC}, {0x23F0, 0x23F0},
      {0x23F3, 0x23F3}, {0x25FD, 0x25FE}, {0x2614, 0x2615},
      {0x2648, 0x2653}, {0x267F, 0x267F}, {0x2693, 0x2693},
      {0x26A1, 0x26A1}, {0x26AA, 0x26AB}, {0x26BD, 0x26BE},
      {0x26C4, 0x26C5}, {0x26CE, 0x26CE}, {0x26D4, 0x26D4},
      {0x26EA, 0x26EA}, {0x26F2, 0x26F3}, {0x26F5, 0x26F5},
      {0x26FA, 0x26FA}, {0x26FD, 0x26FD}, {0x2705, 0x2705},
      {0x270A, 0x270B}, {0x2728, 0x2728}, {0x274C, 0x274C},
      {0x274E, 0x274E}, {0x2753, 0x2755}, {0x2757, 0x2757},
      {0x2795, 0x2797}, {0x27B0, 0x27B0}, {0x27BF, 0x27BF},
      {0x2B1B, 0x2B1C}, {0x2B50, 0x2B50}, {0x2B55, 0x2B55},
      {0x1F004, 0x1F004}, {0x1F0CF, 0x1F0CF}, {0x1F18E, 0x1F18E},
      {0x1F191, 0x1F19A}, {0x1F201, 0x1F202}, {0x1F21A, 0x1F21A},
      {0x1F22F, 0x1F22F}, {0x1F232, 0x1F23A}, {0x1F250, 0x1F251},
      {0x1F300, 0x1F3FF}, {0x1F400, 0x1F5FF}, {0x1F600, 0x1F64F},
      {0x1F680, 0x1F6FF}, {0x1F7E0, 0x1F7F0}, {0x1F900, 0x1F9FF},
      {0x1FA70, 0x1FAFF},
  };
  for (const auto [lo, hi] : ranges)
    if (in(cp, lo, hi))
      return true;
  return false;
}

// What U+FE0F may turn into emoji, and what may follow a ZWJ. Broader
// than the table above because the selector (or the joiner) has already
// said what the author meant.
inline bool pictographic(std::uint32_t cp) {
  return cp == 0x00A9 || cp == 0x00AE || cp == 0x203C || cp == 0x2049 ||
         cp == 0x2122 || cp == 0x2139 || in(cp, 0x2194, 0x2199) ||
         in(cp, 0x21A9, 0x21AA) || in(cp, 0x231A, 0x2328) || cp == 0x2388 ||
         cp == 0x23CF || in(cp, 0x23E9, 0x23FA) || cp == 0x24C2 ||
         in(cp, 0x25AA, 0x25FE) || in(cp, 0x2600, 0x27BF) ||
         in(cp, 0x2934, 0x2935) || in(cp, 0x2B00, 0x2BFF) || cp == 0x3030 ||
         cp == 0x303D || cp == 0x3297 || cp == 0x3299 ||
         in(cp, 0x1F000, 0x1FAFF);
}

inline bool regional(std::uint32_t cp) { return in(cp, 0x1F1E6, 0x1F1FF); }
inline bool skin_tone(std::uint32_t cp) { return in(cp, 0x1F3FB, 0x1F3FF); }

struct Cursor {
  std::string_view text;
  std::size_t at = 0;

  // Codepoint and its byte length at a position, {0, 0} at the end or on
  // bytes that are not UTF-8, which stay text and are somebody else's
  // problem to have replaced.
  std::pair<std::uint32_t, std::size_t> peek(std::size_t pos) const {
    if (pos >= text.size())
      return {0, 0};
    const unsigned char lead =
        static_cast<unsigned char>(text[pos]);
    const std::size_t need = lead < 0x80 ? 1 : (lead & 0xE0) == 0xC0 ? 2
                             : (lead & 0xF0) == 0xE0 ? 3
                             : (lead & 0xF8) == 0xF0 ? 4
                                                     : 0;
    if (need == 0 || pos + need > text.size())
      return {0, 0};
    std::size_t len = 0;
    const std::uint32_t cp = font_coverage::decode_utf8(
        reinterpret_cast<const unsigned char *>(text.data()) + pos, len);
    if (len == 0 || pos + len > text.size())
      return {0, 0};
    return {cp, len};
  }
  std::pair<std::uint32_t, std::size_t> peek() const { return peek(at); }
  bool take(std::uint32_t want) {
    const auto [cp, len] = peek();
    if (len == 0 || cp != want)
      return false;
    at += len;
    return true;
  }
};

// One base with its selector and skin tone, or 0 if what is here is not
// a colour base. joined is true after a ZWJ, where a pictographic base
// needs no selector of its own (the gender signs in a profession, for
// one) because the sequence already declared itself.
inline std::size_t colour_base(Cursor &c, bool joined) {
  const std::size_t start = c.at;
  const auto [cp, len] = c.peek();
  if (len == 0 || skin_tone(cp) || regional(cp))
    return 0;
  const auto [next, next_len] = c.peek(start + len);
  if (next == 0xFE0E) // the author asked for text
    return 0;
  const bool selected = next == 0xFE0F && pictographic(cp);
  if (!emoji_presentation(cp) && !selected && !(joined && pictographic(cp)))
    return 0;
  c.at += len;
  if (next_len && (next == 0xFE0F))
    c.at += next_len;
  const auto [tone, tone_len] = c.peek();
  if (tone_len && skin_tone(tone))
    c.at += tone_len;
  // A tag flag: the black flag and its subdivision tags are one glyph.
  if (cp == 0x1F3F4) {
    while (true) {
      const auto [tag, tag_len] = c.peek();
      if (!tag_len || !in(tag, 0xE0020, 0xE007F))
        break;
      c.at += tag_len;
      if (tag == 0xE007F)
        break;
    }
  }
  return c.at - start;
}

// The colour cluster starting at c.at, or 0. Leaves the cursor at the
// end of the cluster on success and where it was on failure.
inline std::size_t colour_cluster(Cursor &c) {
  const std::size_t start = c.at;
  const auto [cp, len] = c.peek();
  if (len == 0)
    return 0;

  // A flag is a pair, and a lone regional indicator is not half a flag
  // anybody can draw: it stays text and gets the replacement.
  if (regional(cp)) {
    const auto [second, second_len] = c.peek(start + len);
    if (!second_len || !regional(second))
      return 0;
    c.at += len + second_len;
    return c.at - start;
  }

  // A keycap starts as ASCII, which is why the fast path below only asks
  // whether the string holds a non-ASCII byte somewhere.
  if (cp == '#' || cp == '*' || in(cp, '0', '9')) {
    Cursor probe = c;
    probe.at += len;
    probe.take(0xFE0F);
    if (!probe.take(0x20E3))
      return 0;
    c = probe;
    return c.at - start;
  }

  if (!colour_base(c, /*joined=*/false))
    return 0;
  while (true) {
    Cursor probe = c;
    if (!probe.take(0x200D) || !colour_base(probe, /*joined=*/true))
      break;
    c = probe;
  }
  return c.at - start;
}

} // namespace detail

// Whether segment() could find anything. One byte scan, so a label of
// plain ASCII never allocates and never decodes.
inline bool may_contain(std::string_view text) {
  for (const char ch : text)
    if (static_cast<unsigned char>(ch) >= 0x80)
      return true;
  return false;
}

// The string as alternating text and colour clusters, in order, covering
// every byte. Text is merged, so a caller draws it in as few outline
// runs as the emoji allow.
inline std::vector<Segment> segment(std::string_view text) {
  std::vector<Segment> out;
  detail::Cursor c{text, 0};
  std::size_t text_start = 0;
  const auto flush_text = [&](std::size_t end) {
    if (end > text_start)
      out.push_back({text_start, end, false});
  };
  while (c.at < text.size()) {
    const std::size_t start = c.at;
    if (detail::colour_cluster(c)) {
      flush_text(start);
      out.push_back({start, c.at, true});
      text_start = c.at;
      continue;
    }
    const auto [cp, len] = c.peek();
    (void)cp;
    c.at += len ? len : 1;
  }
  flush_text(text.size());
  return out;
}

// ---- The atlas, CPU side -------------------------------------------------
//
// Pages rather than one growing texture: a quad already queued this
// frame holds UVs, and growing the image under it would move every glyph
// it names. A new page moves nothing. 1024 square is 4 MB a page and
// hundreds of clusters at label sizes; the first page is allocated by
// the first emoji, so a game with none pays nothing.

inline constexpr int kPageSize = 1024;

struct Slot {
  int page = -1;
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

struct Glyph {
  Slot slot;
  float advance = 0.f;
  float left = 0.f;
  float top = 0.f;
  // The em the raster was made at. Sizes are quantised to whole device
  // pixels, because an auto-fitting label and a zoom animation between
  // them ask for every size there is; the caller scales the quad by
  // asked / raster_em, so geometry stays exact and the art is within
  // half a pixel of its size.
  float raster_em = 0.f;
};

struct Page {
  std::vector<std::uint8_t> rgba;
  int shelf_x = 1;
  int shelf_y = 1;
  int shelf_height = 0;
  bool dirty = true;
};

namespace detail {

struct State {
  Provider provider;
  std::vector<Page> pages;
  // Refusals are cached too: a cluster the system cannot draw is asked
  // about every frame its message is on screen otherwise.
  std::map<std::string, std::optional<Glyph>> cache;
  std::uint64_t generation = 0;
};

inline State &state() {
  static State s;
  return s;
}

inline std::optional<Slot> place(State &s, const Raster &r) {
  if (r.width <= 0 || r.height <= 0 || r.width + 2 > kPageSize ||
      r.height + 2 > kPageSize ||
      r.rgba.size() !=
          static_cast<std::size_t>(r.width) * static_cast<std::size_t>(r.height) * 4)
    return std::nullopt;
  const auto fresh_page = [&s] {
    Page p;
    p.rgba.assign(static_cast<std::size_t>(kPageSize) * kPageSize * 4, 0);
    s.pages.push_back(std::move(p));
  };
  if (s.pages.empty())
    fresh_page();
  if (s.pages.back().shelf_x + r.width + 1 > kPageSize) {
    Page &p = s.pages.back();
    p.shelf_y += p.shelf_height + 1;
    p.shelf_x = 1;
    p.shelf_height = 0;
  }
  if (s.pages.back().shelf_y + r.height + 1 > kPageSize)
    fresh_page();
  Page &p = s.pages.back();
  Slot slot{static_cast<int>(s.pages.size()) - 1, p.shelf_x, p.shelf_y,
            r.width, r.height};
  for (int y = 0; y < r.height; y++) {
    const std::size_t dst =
        (static_cast<std::size_t>(slot.y + y) * kPageSize + slot.x) * 4;
    const std::size_t src = static_cast<std::size_t>(y) * r.width * 4;
    std::copy_n(r.rgba.begin() + static_cast<std::ptrdiff_t>(src),
                static_cast<std::size_t>(r.width) * 4,
                p.rgba.begin() + static_cast<std::ptrdiff_t>(dst));
  }
  p.shelf_x += r.width + 1;
  p.shelf_height = std::max(p.shelf_height, r.height);
  p.dirty = true;
  return slot;
}

} // namespace detail

inline bool has_provider() { return static_cast<bool>(detail::state().provider); }

// Changes whenever the provider does, so a measurement memo and a GPU
// page can tell that what they hold is about a different face.
inline std::uint64_t generation() { return detail::state().generation; }

// Installs (or, with an empty Provider, removes) the colour face. The
// atlas goes with it: its pages are the old provider's art.
inline void set_provider(Provider provider) {
  detail::State &s = detail::state();
  s.provider = std::move(provider);
  s.pages.clear();
  s.cache.clear();
  s.generation++;
}

inline std::vector<Page> &pages() { return detail::state().pages; }
inline std::size_t cached_count() { return detail::state().cache.size(); }

// The glyph for a cluster at an em size in device pixels, rasterising
// and atlasing it the first time. Null with no provider, or when the
// provider cannot draw it -- the caller then treats the cluster as text.
inline const Glyph *glyph_for(std::string_view cluster, float em_px) {
  detail::State &s = detail::state();
  if (!s.provider || cluster.empty() || !std::isfinite(em_px) || em_px <= 0.f)
    return nullptr;
  const int em = std::clamp(static_cast<int>(std::lround(em_px)), 4, 512);
  std::string key(cluster);
  key.push_back('\0');
  key.append(std::to_string(em));
  const auto found = s.cache.find(key);
  if (found != s.cache.end())
    return found->second ? &*found->second : nullptr;

  std::optional<Glyph> glyph;
  if (const std::optional<Raster> raster =
          s.provider(cluster, static_cast<float>(em))) {
    if (raster->advance > 0.f && std::isfinite(raster->advance)) {
      if (const std::optional<Slot> slot = detail::place(s, *raster))
        glyph = Glyph{*slot, raster->advance, raster->left, raster->top,
                      static_cast<float>(em)};
    }
  }
  const auto [it, inserted] = s.cache.emplace(std::move(key), glyph);
  (void)inserted;
  return it->second ? &*it->second : nullptr;
}

} // namespace afterhours::color_glyph
