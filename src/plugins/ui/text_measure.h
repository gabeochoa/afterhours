#pragma once

// Measuring and wrapping text, for apps.
//
// The ui::detail helpers want a `measure` callable the caller builds out of
// FontManager; these take a font name and size and do that lookup themselves.
// Same TextMeasureCache -> FontManager path as the layout pass
// (AutoLayout::get_text_size_for_axis), so the two answers cannot drift.

#include <bit>
#include <string>
#include <string_view>
#include <vector>

#include "text_cache.h"
#include "../../ecs.h"
#include "text_selection.h"
#include "ui_core_components.h"

namespace afterhours {
namespace ui {

/// Size of a single line, no wrapping. Cache first, FontManager second.
inline Vector2Type measure_text_line(const std::string &text,
                                     const std::string &font_name,
                                     float font_size, float spacing = 1.f) {
  if (auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>())
    return cache->measure(text, font_name, font_size, spacing);
  auto *fonts = EntityHelper::get_singleton_cmp<FontManager>();
  if (!fonts)
    return {0.f, 0.f};
  return measure_text(fonts->get_font(font_name), text.c_str(), font_size,
                      spacing);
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
                                          float spacing = 1.f) {
  return detail::wrap_text_to_width(
      text, max_width, [&](const std::string &s) {
        return measure_text_line(s, font_name, font_size, spacing).x;
      });
}

inline std::vector<detail::WrappedLine>
wrap_text_lines(const std::string &text, float max_width,
                const std::string &font_name, float font_size,
                float spacing = 1.f) {
  return detail::wrap_lines(text, max_width, [&](const std::string &s) {
    return measure_text_line(s, font_name, font_size, spacing).x;
  });
}

/// How many lines `text` would occupy at `max_width`, without building them.
/// The same break rule wrap_text collects from, so a box sized by this and
/// drawn wrapped cannot disagree by a line. Honors hard '\n'; a word wider
/// than max_width breaks between grapheme clusters.
inline std::size_t wrapped_line_count(const std::string &text, float max_width,
                                      const std::string &font_name,
                                      float font_size, float spacing = 1.f) {
  return detail::wrapped_line_count(
      text, max_width, [&](const std::string &s) {
        return measure_text_line(s, font_name, font_size, spacing).x;
      });
}

using WrapChunkState = detail::WrapChunkState;

namespace detail {
// The first chunk locks the font for the stream, like the width: lines
// already emitted were measured with it, so a mid-stream font/size/
// spacing change keeps measuring with the locked face. A new state
// rewraps with the new face.
inline void lock_wrap_font(WrapChunkState &state, const std::string &font_name,
                           float font_size, float spacing) {
  if (!state.font_locked) {
    state.font_locked = true;
    state.font_name = font_name;
    state.font_size_bits = std::bit_cast<std::uint32_t>(font_size);
    state.spacing_bits = std::bit_cast<std::uint32_t>(spacing);
  }
}
} // namespace detail

/// Wrap one chunk of a stream. Lines are emitted as soon as they are
/// final; finish_wrap_text_chunk flushes the last paragraph. The first
/// call locks max_width and the font for the stream.
inline std::vector<detail::WrappedLine>
wrap_text_chunk(WrapChunkState &state, std::string_view chunk, float max_width,
                const std::string &font_name, float font_size,
                float spacing = 1.f) {
  detail::lock_wrap_font(state, font_name, font_size, spacing);
  return detail::wrap_chunk(state, chunk, max_width,
                            [&](const std::string &s) {
                              return measure_text_line(
                                         s, state.font_name,
                                         std::bit_cast<float>(
                                             state.font_size_bits),
                                         std::bit_cast<float>(
                                             state.spacing_bits))
                                  .x;
                            });
}

inline std::vector<detail::WrappedLine>
finish_wrap_text_chunk(WrapChunkState &state, float max_width,
                       const std::string &font_name, float font_size,
                       float spacing = 1.f) {
  detail::lock_wrap_font(state, font_name, font_size, spacing);
  return detail::finish_wrap_chunk(state, max_width,
                                   [&](const std::string &s) {
                                     return measure_text_line(
                                                s, state.font_name,
                                                std::bit_cast<float>(
                                                    state.font_size_bits),
                                                std::bit_cast<float>(
                                                    state.spacing_bits))
                                         .x;
                                   });
}

/// Width, height and line count of `text` laid out at `max_width` -- the
/// answer to "how tall is this paragraph".
inline detail::WrappedTextMetrics
measure_text_wrapped(const std::string &text, float max_width,
                     const std::string &font_name, float font_size,
                     float spacing = 1.f) {
  return detail::measure_wrapped(
      text, max_width, [&](const std::string &s) {
        return measure_text_line(s, font_name, font_size, spacing);
      });
}

} // namespace ui
} // namespace afterhours
