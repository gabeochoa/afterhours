#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "../../../ecs.h"
#include "../text_selection.h"

namespace afterhours {
namespace text_input {

/// A visual line after word wrapping.
/// Multiple VisualLines may correspond to one source line.
struct VisualLine {
  size_t source_offset = 0; // Byte offset in source text
  size_t length = 0;        // Bytes in this visual line
  float y_position = 0.f;   // Pixel Y from top of text area
  float width = 0.f;        // Pixel width of this line

  [[nodiscard]] size_t end_offset() const { return source_offset + length; }
};

/// Caches word-wrapped layout for efficient rendering.
/// Rebuild when text changes, wrap width changes, or font changes.
///
/// Wrapping itself is ui::detail::wrap_lines -- the same primitive both
/// renderers use -- so an edited line breaks exactly where a drawn one does.
/// What this adds is the mapping the renderer does not need and an editor
/// cannot work without: which source byte each visual line starts at.
struct TextLayoutCache {
  std::vector<VisualLine> lines_;
  float total_height_ = 0.f;
  float max_width_ = 0.f;
  std::string cached_text_;
  float cached_wrap_width_ = 0.f;
  float cached_line_height_ = 0.f;
  uint64_t cached_measure_key_ = 0;
  ui::TextDirection direction_ = ui::TextDirection::Auto;
  bool has_cache_ = false;

  /// Rebuild layout from text.
  /// @param text The source text
  /// @param wrap_width Maximum line width in pixels (0 = no wrap)
  /// @param line_height Height of each line in pixels
  /// @param measure_fn Function to measure text width: (string_view) -> float
  template <typename MeasureFn>
  void rebuild(std::string_view text, float wrap_width, float line_height,
               MeasureFn measure_fn, uint64_t measure_key = 0,
               ui::TextDirection direction = ui::TextDirection::Auto) {
    if (has_cache_ && cached_measure_key_ == measure_key &&
        cached_wrap_width_ == wrap_width &&
        cached_line_height_ == line_height && cached_text_ == text &&
        direction_ == direction)
      return;
    direction_ = direction;
    lines_.clear();
    total_height_ = 0.f;
    max_width_ = 0.f;

    const std::string source(text);
    // No-wrap still has to honour hard breaks, and a width nothing reaches is
    // how wrap_lines expresses that (max_width <= 0 means "one line").
    const float width = wrap_width > 0.f ? wrap_width : 1e9f;
    float y = 0.f;
    for (const ui::detail::WrappedLine &line : ui::detail::wrap_lines(
             source, width,
             [&](const std::string &s) {
               return measure_fn(std::string_view(s));
             },
             direction)) {
      lines_.push_back({line.begin, line.end - line.begin, y, line.width});
      max_width_ = std::max(max_width_, line.width);
      y += line_height;
    }

    // Ensure at least one line
    if (lines_.empty()) {
      lines_.push_back({0, 0, 0.f, 0.f});
      y = line_height;
    }

    total_height_ = y;
    cached_text_ = source;
    cached_wrap_width_ = wrap_width;
    cached_line_height_ = line_height;
    cached_measure_key_ = measure_key;
    has_cache_ = true;
  }

  [[nodiscard]] const std::vector<VisualLine> &lines() const { return lines_; }
  [[nodiscard]] ui::TextDirection direction() const { return direction_; }

  /// A row's clusters in visual order, or the answer every caret, click and
  /// selection band on that row has to come from. The direction is the
  /// paragraph's, not the row's, since a wrapped Arabic message doesn't
  /// stop being Arabic on the row that starts with a filename.
  [[nodiscard]] ui::bidi::Line bidi_line(std::string_view source,
                                         size_t index) const {
    const VisualLine &l = line(index);
    const std::string row = line_text(source, index);
    return ui::bidi::order_line(
        row, l.source_offset,
        ui::bidi::direction_at(source, l.source_offset, direction_));
  }
  [[nodiscard]] float total_height() const { return total_height_; }
  [[nodiscard]] float max_width() const { return max_width_; }
  [[nodiscard]] size_t line_count() const { return lines_.size(); }

  /// Find visual line index containing byte offset.
  /// The last line starting at or before `offset`: a cursor sitting at the end
  /// of a line belongs to that line, not to the next one and not to the last.
  [[nodiscard]] size_t line_at_offset(size_t offset) const {
    if (lines_.empty())
      return 0;
    size_t found = 0;
    for (size_t i = 0; i < lines_.size(); ++i) {
      if (lines_[i].source_offset > offset)
        break;
      found = i;
    }
    return found;
  }

  /// Byte offset of `offset` measured from the start of its visual line.
  [[nodiscard]] size_t column_at_offset(size_t offset) const {
    const VisualLine &l = line(line_at_offset(offset));
    if (offset <= l.source_offset)
      return 0;
    return std::min(offset - l.source_offset, l.length);
  }

  /// Find visual line index at pixel Y position
  [[nodiscard]] size_t line_at_y(float y, float line_height) const {
    if (y < 0 || lines_.empty() || line_height <= 0.f)
      return 0;
    size_t line = static_cast<size_t>(y / line_height);
    return std::min(line, lines_.size() - 1);
  }

  /// Get Y position for a byte offset
  [[nodiscard]] float y_for_offset(size_t offset) const {
    size_t line = line_at_offset(offset);
    return line < lines_.size() ? lines_[line].y_position : 0.f;
  }

  /// Get the visual line at an index
  [[nodiscard]] const VisualLine &line(size_t index) const {
    return lines_[std::min(index, lines_.size() - 1)];
  }

  /// The text of a visual line, sliced out of the source it was built from.
  [[nodiscard]] std::string line_text(std::string_view source,
                                      size_t index) const {
    const VisualLine &l = line(index);
    if (l.source_offset >= source.size())
      return "";
    return std::string(
        source.substr(l.source_offset,
                      std::min(l.length, source.size() - l.source_offset)));
  }
};

// Selection geometry over a wrapped block, in SOURCE byte offsets.
//
// ui::text_selection has equivalents, but they index into joined_text(), where
// a soft break becomes a '\n' the source never had -- fine for a read-only
// block, wrong for an editor whose cursor is a source offset. These take the
// same offsets the caret and the storage use.

/// Byte offset nearest a point local to the text block's top left.
template <typename MeasureFn>
inline size_t offset_at_point(const TextLayoutCache &cache,
                              std::string_view source, Vector2Type local,
                              float line_height, MeasureFn &&measure) {
  if (cache.line_count() == 0)
    return 0;
  const size_t row = cache.line_at_y(local.y, line_height);
  return ui::bidi::offset_at_x(cache.bidi_line(source, row), local.x,
                               std::forward<MeasureFn>(measure));
}

/// The bands a range covers, a row at a time. A range can cover two
/// stretches of one row when it starts inside a right-to-left run, so this
/// isn't one rectangle a row and shouldn't be drawn as though it were.
/// `origin` is the block's top left.
template <typename MeasureFn>
inline std::vector<RectangleType>
selection_rects(const TextLayoutCache &cache, std::string_view source,
                size_t start, size_t end, Vector2Type origin,
                float line_height, MeasureFn &&measure) {
  std::vector<RectangleType> rects;
  if (start >= end)
    return rects;

  for (size_t row = 0; row < cache.line_count(); row++) {
    const VisualLine &l = cache.line(row);
    // The break between rows is not drawn, so a range covering only it
    // contributes nothing on its own.
    if (l.end_offset() <= start || l.source_offset >= end)
      continue;
    auto bands = ui::bidi::selection_rects(
        cache.bidi_line(source, row), start, end,
        Vector2Type{origin.x,
                    origin.y + line_height * static_cast<float>(row)},
        line_height, measure);
    rects.insert(rects.end(), bands.begin(), bands.end());
  }
  return rects;
}

/// ECS component wrapper for TextLayoutCache
struct HasTextLayoutCache : BaseComponent {
  TextLayoutCache cache;
  uint64_t cached_version = 0; // For invalidation
  float cached_wrap_width = 0.f;
  float cached_line_height = 0.f;

  HasTextLayoutCache() = default;
};

} // namespace text_input
} // namespace afterhours
