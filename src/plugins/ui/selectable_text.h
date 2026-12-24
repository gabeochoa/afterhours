#pragma once


#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "../../ecs.h"
#include "text_input/text_layout.h"
#include "text_selection.h"
#include "ui_core_components.h"

namespace afterhours {
namespace ui {

struct HasSelectableText : BaseComponent {
  text_input::TextLayoutCache layout;
  std::string cached_text;
  float cached_wrap_width = -1.f;
  float cached_font_size = -1.f;
  float cached_line_height = -1.f;
  float cached_horizontal_scale = 1.f;
  TextDirection cached_direction = TextDirection::Auto;
  text_selection::ClickStreak clicks;
};

namespace selectable_text {

inline float line_shift(TextAlignment alignment, float avail_width,
                        float line_width) {
  switch (alignment) {
  case TextAlignment::Center:
    return std::max(0.f, (avail_width - line_width) * 0.5f);
  case TextAlignment::Right:
    return std::max(0.f, avail_width - line_width);
  case TextAlignment::Left:
  case TextAlignment::None:
    break;
  }
  return 0.f;
}

template <typename MeasureFn>
inline bool refresh_layout(HasSelectableText &sel, const std::string &text,
                           float wrap_width, float font_size,
                           float line_height, float horizontal_scale,
                           MeasureFn &&measure,
                           TextDirection direction = TextDirection::Auto) {
  if (sel.cached_text == text && sel.cached_wrap_width == wrap_width &&
      sel.cached_font_size == font_size &&
      sel.cached_line_height == line_height &&
      sel.cached_horizontal_scale == horizontal_scale &&
      sel.cached_direction == direction)
    return false;
  sel.layout.rebuild(text, wrap_width, line_height,
                     std::forward<MeasureFn>(measure), 0, direction);
  sel.cached_direction = direction;
  sel.cached_text = text;
  sel.cached_wrap_width = wrap_width;
  sel.cached_font_size = font_size;
  sel.cached_line_height = line_height;
  sel.cached_horizontal_scale = horizontal_scale;
  return true;
}

template <typename MeasureFn>
inline size_t offset_at(const text_input::TextLayoutCache &cache,
                        std::string_view source, Vector2Type local,
                        float line_height, TextAlignment alignment,
                        float avail_width, MeasureFn &&measure) {
  if (cache.line_count() == 0 || line_height <= 0.f)
    return 0;
  const size_t row = cache.line_at_y(local.y, line_height);
  const float shift =
      line_shift(alignment, avail_width, cache.line(row).width);
  return bidi::offset_at_x(cache.bidi_line(source, row), local.x - shift,
                           std::forward<MeasureFn>(measure));
}

template <typename MeasureFn>
inline std::vector<RectangleType>
selection_rects(const text_input::TextLayoutCache &cache,
                std::string_view source, text_selection::Range range,
                Vector2Type origin, float line_height,
                TextAlignment alignment, float avail_width,
                MeasureFn &&measure) {
  std::vector<RectangleType> rects;
  if (range.empty())
    return rects;
  for (size_t row = 0; row < cache.line_count(); row++) {
    const text_input::VisualLine &line = cache.line(row);
    if (line.end_offset() <= range.start || line.source_offset >= range.end)
      continue;
    const float shift = line_shift(alignment, avail_width, line.width);
    auto bands = bidi::selection_rects(
        cache.bidi_line(source, row), range.start, range.end,
        Vector2Type{origin.x + shift,
                    origin.y + line_height * static_cast<float>(row)},
        line_height, measure);
    rects.insert(rects.end(), bands.begin(), bands.end());
  }
  return rects;
}

inline void apply_click(text_selection::Selection &sel, const std::string &text,
                        size_t pos, int streak, bool extend) {
  if (streak >= 3) {
    const text_selection::Range r = text_selection::line_range_at(text, pos);
    sel.anchor = r.start;
    sel.cursor = r.end;
  } else if (streak == 2) {
    const text_selection::Range r = text_selection::word_range_at(text, pos);
    sel.anchor = r.start;
    sel.cursor = r.end;
  } else if (extend) {
    sel.cursor = pos;
  } else {
    sel.collapse_to(pos);
  }
}

}
}
}
