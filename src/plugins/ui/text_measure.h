#pragma once

// Measuring and wrapping text, for apps.
//
// The ui::detail helpers want a `measure` callable the caller builds out of
// FontManager; these take a font name and size and do that lookup themselves.
// Same TextMeasureCache -> FontManager path as the layout pass
// (AutoLayout::get_text_size_for_axis), so the two answers cannot drift.

#include <string>
#include <vector>

#include "text_cache.h"
#include "../../ecs.h"
#include "text_selection.h"
#include "ui_core_components.h"

namespace afterhours {
namespace ui {

/// Size of a single line, no wrapping. Cache first, FontManager second.
/// Effects matter only through their squeeze, which scales the advance the
/// same way layout and the renderers do.
inline Vector2Type measure_text_line(const std::string &text,
                                     const std::string &font_name,
                                     float font_size, float spacing = 1.f,
                                     const TextEffects &effects = {},
                                     bool tabular_numbers = false) {
  const auto one = [&](const std::string &s) {
    if (auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>())
      return cache->measure(s, font_name, font_size, spacing);
    if (auto *fonts = EntityHelper::get_singleton_cmp<FontManager>())
      return measure_text(fonts->get_font(font_name), s.c_str(), font_size,
                          spacing);
    return Vector2Type{0.f, 0.f};
  };
  // The cache stays untabular and shared, the way it stays unsqueezed:
  // digits widen to their cell on top of whatever the face measured.
  Vector2Type measured =
      detail::measure_with_tabular(text, tabular_numbers, one);
  measured.x *= effects.scale_x();
  return measured;
}

inline float monospace_cell_advance(const std::string &font_name,
                                    float font_size) {
  auto *fonts = EntityHelper::get_singleton_cmp<FontManager>();
  if (!fonts)
    return 0.f;
  return afterhours::monospace_cell_advance(fonts->get_font(font_name),
                                            font_size);
}

/// Lines `text` would occupy at `max_width`. Honors hard '\n'. A word wider
/// than max_width is broken between grapheme clusters.
inline std::vector<std::string> wrap_text(const std::string &text,
                                          float max_width,
                                          const std::string &font_name,
                                          float font_size,
                                          float spacing = 1.f,
                                          const TextEffects &effects = {},
                                          bool tabular_numbers = false) {
  return detail::wrap_text_to_width(text, max_width, [&](const std::string &s) {
    return measure_text_line(s, font_name, font_size, spacing, effects,
                             tabular_numbers)
        .x;
  });
}

inline std::vector<detail::WrappedLine>
wrap_text_lines(const std::string &text, float max_width,
                const std::string &font_name, float font_size,
                float spacing = 1.f, const TextEffects &effects = {},
                bool tabular_numbers = false) {
  return detail::wrap_lines(text, max_width, [&](const std::string &s) {
    return measure_text_line(s, font_name, font_size, spacing, effects,
                             tabular_numbers)
        .x;
  });
}

/// Width, height and line count of `text` laid out at `max_width` -- the
/// answer to "how tall is this paragraph".
inline detail::WrappedTextMetrics
measure_text_wrapped(const std::string &text, float max_width,
                     const std::string &font_name, float font_size,
                     float spacing = 1.f,
                     const TextEffects &effects = {},
                     bool tabular_numbers = false) {
  return detail::measure_wrapped(text, max_width, [&](const std::string &s) {
    return measure_text_line(s, font_name, font_size, spacing, effects,
                             tabular_numbers);
  });
}

} // namespace ui
} // namespace afterhours
