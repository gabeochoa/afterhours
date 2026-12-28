#pragma once

// How far text advances beyond the face's own glyph widths: em tracking
// and tabular digits, in one place so layout, both renderers and
// selection can't each answer it differently.
//
// The historical spacing is a constant. Every caller asked the backend
// for `1 + letter_spacing`, and the backends don't even agree about
// that 1: raylib adds it between every pair of glyphs, while sokol
// subtracts it back off before handing the rest to fontstash (so on
// sokol the constant is invisible and on raylib it's a real pixel per
// gap, whatever the font size). Dropping the constant everywhere would
// therefore move every existing raylib label and tighten sokol text
// below the face's own advances. Em tracking is opt-in instead:
// tracking_em() returns the backend argument that produces exactly the
// em amount between glyphs, with no constant hiding in it, and a label
// that never asks for em keeps the pixels it always had.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "../../config.h"
#include "../../developer.h"

namespace afterhours {
namespace ui {

// The spacing argument that puts `em` ems of tracking between glyphs at
// `font_px`. 0.05em at 20px and at 40px then read as the same tracking,
// which a pixel constant never did. Negative values tighten.
inline float tracking_em(float font_px, float em) {
  if (!std::isfinite(font_px) || font_px <= 0.f || !std::isfinite(em))
    return 1.f; // the historical constant, rather than a broken advance
  const float extra = em * font_px;
#ifdef AFTER_HOURS_SOKOL
  // Sokol's measure and draw both subtract 1 (see its font_helper.h), so
  // the argument has to carry it back for the gap to be the em amount.
  return 1.f + extra;
#else
  // Raylib adds the argument verbatim. The none and psx backends have no
  // glyphs and pass spacing to an installed measure function; they take
  // raylib's convention, which is the one their stubs mimic.
  return extra;
#endif
}

// What a label asks for beyond a pixel letter_spacing. Kept together
// because it travels through the same measurement and draw calls, and
// because em has to be resolved against a size that auto-fit only knows
// partway through its search.
struct TextAdvance {
  std::optional<float> letter_spacing_em;
  bool tabular_numbers = false;

  // Backend spacing argument at this size. Em wins over pixels; the
  // config builders clear whichever one didn't come last, so the two
  // only coexist when a caller sets fields by hand.
  float spacing(float font_px, float letter_spacing_px = 0.f) const {
    return letter_spacing_em.has_value()
               ? tracking_em(font_px, *letter_spacing_em)
               : 1.f + letter_spacing_px;
  }
  // The render command buffer stores letter_spacing and adds the 1 back
  // at replay, so an em-resolved size travels as spacing minus 1.
  float letter_spacing(float font_px, float letter_spacing_px = 0.f) const {
    return spacing(font_px, letter_spacing_px) - 1.f;
  }
  bool any() const {
    return letter_spacing_em.has_value() || tabular_numbers;
  }
};

namespace detail {

// ASCII digits only, on purpose. A face's Arabic-Indic or fullwidth
// digits have their own widths and their own idea of a column, and
// forcing them into the ASCII cell would be worse than leaving them.
inline bool is_tabular_digit(char c) { return c >= '0' && c <= '9'; }

inline bool has_tabular_digit(const std::string &text) {
  return std::any_of(text.begin(), text.end(), is_tabular_digit);
}

// The widest digit advance, not '0': in a proportional face an 8 can be
// wider than a 0, and a cell narrower than its glyph overlaps the next
// column. `measure` answers one line at the size and spacing in play.
template <typename Measure>
float tabular_digit_cell(Measure &&measure) {
  float cell = 0.f;
  for (char d = '0'; d <= '9'; ++d)
    cell = std::max(cell, measure(std::string(1, d)).x);
  return cell;
}

// One line with every digit given the cell advance. The base measurement
// still comes from the backend for the whole string, so kerning and the
// backend's spacing quirks stay whatever they were; tabular only adds
// back what each narrow digit fell short of the cell.
template <typename Measure>
Vector2Type measure_tabular_line(const std::string &text, Measure &&measure) {
  Vector2Type out = measure(text);
  if (!has_tabular_digit(text))
    return out;
  const float cell = tabular_digit_cell(measure);
  if (cell <= 0.f)
    return out;
  for (char c : text)
    if (is_tabular_digit(c))
      out.x += std::max(0.f, cell - measure(std::string(1, c)).x);
  return out;
}

// `measure` with tabular digits applied when asked. Hard breaks measure
// per line for width (the widest line decides) while the height stays
// the backend's answer for the whole block.
template <typename Measure>
Vector2Type measure_with_tabular(const std::string &text, bool tabular,
                                 Measure &&measure) {
  if (!tabular || !has_tabular_digit(text))
    return measure(text);
  if (text.find('\n') == std::string::npos)
    return measure_tabular_line(text, measure);
  Vector2Type out = measure(text);
  float widest = 0.f;
  size_t begin = 0;
  while (begin <= text.size()) {
    const size_t end = text.find('\n', begin);
    const std::string line =
        text.substr(begin, end == std::string::npos ? end : end - begin);
    widest = std::max(widest, measure_tabular_line(line, measure).x);
    if (end == std::string::npos)
      break;
    begin = end + 1;
  }
  out.x = std::max(out.x, widest);
  return out;
}

struct TabularToken {
  std::string text;
  float x = 0.f; // draw origin, relative to the line's origin
  float width = 0.f;
  bool digit = false;
};

// Where each run of one line draws under tabular digits: digits alone
// and centred in their cell, everything else in runs, so shaping and
// kerning inside a word survive. A run's natural start comes from
// measuring the prefix up to its end rather than summing run widths,
// because the gap between runs belongs to the backend (raylib charges
// spacing per gap, sokol mostly doesn't) and summing would invent or
// lose it. Tabular then shifts each start by what the digits before it
// gained, which is the same correction measure_tabular_line adds, so
// the drawn line ends where the measurement said it would.
template <typename Measure>
std::vector<TabularToken> tabular_tokens(const std::string &text,
                                         Measure &&measure) {
  std::vector<TabularToken> tokens;
  if (text.empty())
    return tokens;
  const float cell = tabular_digit_cell(measure);
  float shift = 0.f;
  size_t i = 0;
  while (i < text.size()) {
    const bool digit = is_tabular_digit(text[i]);
    size_t end = i + 1;
    if (!digit)
      while (end < text.size() && !is_tabular_digit(text[end]))
        ++end;
    TabularToken token;
    token.text = text.substr(i, end - i);
    token.digit = digit;
    token.width = measure(token.text).x;
    const float natural = measure(text.substr(0, end)).x - token.width;
    token.x = natural + shift;
    if (digit && cell > token.width) {
      token.x += (cell - token.width) * 0.5f; // centred, like a real figure
      shift += cell - token.width;
    }
    tokens.push_back(std::move(token));
    i = end;
  }
  return tokens;
}

} // namespace detail
} // namespace ui
} // namespace afterhours
