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
///
/// Arabic measures as the presentation forms it draws as, whether you hand
/// in the logical text or a row layout already ordered: shaping shaped text
/// changes nothing, and lam-alef is one glyph either way.
inline Vector2Type measure_text_line(const std::string &text,
                                     const std::string &font_name,
                                     float font_size, float spacing = 1.f,
                                     const TextEffects &effects = {}) {
  const std::string shaped = shape_arabic_logical(text);
  Vector2Type measured{0.f, 0.f};
  if (auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>())
    measured = cache->measure(shaped, font_name, font_size, spacing);
  else if (auto *fonts = EntityHelper::get_singleton_cmp<FontManager>())
    measured = measure_text(fonts->get_font(font_name), shaped.c_str(),
                            font_size, spacing);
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

/// Lines `text` would occupy at `max_width`, each one in visual order and
/// ready to draw. Honors hard '\n'. A word wider than max_width is broken
/// between grapheme clusters. wrap_text_lines is the one that keeps logical
/// ranges, for callers holding offsets into the source.
inline std::vector<std::string> wrap_text(const std::string &text,
                                          float max_width,
                                          const std::string &font_name,
                                          float font_size,
                                          float spacing = 1.f,
                                          const TextEffects &effects = {},
                                          TextDirection direction = TextDirection::Auto) {
  return detail::wrap_text_to_width(
      text, max_width,
      [&](const std::string &s) {
        return measure_text_line(s, font_name, font_size, spacing, effects).x;
      },
      direction);
}

inline std::vector<detail::WrappedLine>
wrap_text_lines(const std::string &text, float max_width,
                const std::string &font_name, float font_size,
                float spacing = 1.f, const TextEffects &effects = {},
                TextDirection direction = TextDirection::Auto) {
  return detail::wrap_lines(
      text, max_width,
      [&](const std::string &s) {
        return measure_text_line(s, font_name, font_size, spacing, effects).x;
      },
      direction);
}

/// Width, height and line count of `text` laid out at `max_width` -- the
/// answer to "how tall is this paragraph".
inline detail::WrappedTextMetrics
measure_text_wrapped(const std::string &text, float max_width,
                     const std::string &font_name, float font_size,
                     float spacing = 1.f,
                     const TextEffects &effects = {},
                     TextDirection direction = TextDirection::Auto) {
  return detail::measure_wrapped(
      text, max_width,
      [&](const std::string &s) {
        return measure_text_line(s, font_name, font_size, spacing, effects);
      },
      direction);
}

} // namespace ui
} // namespace afterhours
