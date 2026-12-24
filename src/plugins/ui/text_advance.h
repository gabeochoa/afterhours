#pragma once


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

// Opt-in: raylib adds historical +1/gap, sokol subtracts it; em has no constant.
inline float tracking_em(float font_px, float em) {
  if (!std::isfinite(font_px) || font_px <= 0.f || !std::isfinite(em))
    return 1.f; // the historical constant, rather than a broken advance
  const float extra = em * font_px;
#ifdef AFTER_HOURS_SOKOL
  return 1.f + extra;
#else
  return extra;
#endif
}

struct TextAdvance {
  std::optional<float> letter_spacing_em;
  bool tabular_numbers = false;

  float spacing(float font_px, float letter_spacing_px = 0.f) const {
    return letter_spacing_em.has_value()
               ? tracking_em(font_px, *letter_spacing_em)
               : 1.f + letter_spacing_px;
  }
  float letter_spacing(float font_px, float letter_spacing_px = 0.f) const {
    return spacing(font_px, letter_spacing_px) - 1.f;
  }
  bool any() const {
    return letter_spacing_em.has_value() || tabular_numbers;
  }
};

namespace detail {

inline bool is_tabular_digit(char c) { return c >= '0' && c <= '9'; }

inline bool has_tabular_digit(const std::string &text) {
  return std::any_of(text.begin(), text.end(), is_tabular_digit);
}

template <typename Measure>
float tabular_digit_cell(Measure &&measure) {
  float cell = 0.f;
  for (char d = '0'; d <= '9'; ++d)
    cell = std::max(cell, measure(std::string(1, d)).x);
  return cell;
}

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
