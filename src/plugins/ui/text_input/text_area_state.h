#pragma once

#include "concepts.h"
#include "line_index.h"
#include "selection.h"
#include "state.h"
#include "text_layout.h"

namespace afterhours {
namespace text_input {

/// Configuration for text area behavior
struct TextAreaConfig {
  float line_height = 20.f; // Pixels per line
  bool word_wrap = true;    // Enable word wrapping
  size_t max_lines = 0;     // Maximum number of lines (0 = unlimited)
  bool single_line = false; // Enter submits; pasted breaks become spaces
};

/// State component for multiline text input (text area).
/// Extends HasTextInputState with line navigation and layout caching.
template <TextStorage Storage = StringStorage>
struct HasTextAreaStateT : HasTextInputStateT<Storage> {
  LineIndex line_index;         // Row/column mapping
  TextLayoutCache layout_cache; // Word wrap cache
  // Selection lives on HasTextInputStateT as selection_anchor + cursor, which
  // is what both widgets drive. A TextSelection member sat here unused as a
  // third model of the same thing; removed rather than left to be picked up.
  float scroll_offset_y = 0.f;      // Vertical scroll position
  size_t preferred_column = 0;      // For Up/Down preserving column
  uint64_t last_layout_version = 0; // For invalidation
  std::optional<size_t> last_scroll_cursor_position;
  uint64_t last_scroll_layout_version = 0;
  TextAreaConfig area_config;       // Text area specific config

  // The font the field last rendered with. Listeners have to measure text to
  // turn a click into an offset, and they run long after the frame that
  // installed them -- so the measurement inputs live here, not in a capture.
  std::string render_font_name;
  float render_font_size = 0.f;

  HasTextAreaStateT() = default;
  explicit HasTextAreaStateT(const std::string &initial_text,
                             size_t max_len = 0, // 0 = unlimited for text area
                             float blink_rate = 0.53f)
      : HasTextInputStateT<Storage>(initial_text, max_len, blink_rate) {
    rebuild_line_index();
  }

  /// Rebuild line index from current text
  void rebuild_line_index() {
    line_index.rebuild(this->text());
    last_layout_version++;
  }

  /// Check if layout needs rebuilding
  bool needs_layout_rebuild(uint64_t current_version) const {
    return last_layout_version != current_version;
  }

  /// Get current row/column from cursor position
  LineIndex::Position cursor_position_rc() const {
    return line_index.offset_to_position(this->cursor_position);
  }

  /// Get number of lines in the text. SOURCE lines: hard breaks only, so a
  /// long paragraph that wraps onto five rows is still one.
  size_t line_count() const { return line_index.line_count(); }

  /// Visual rows the text last wrapped to, hard breaks and soft wraps both.
  ///
  /// This is the number app-drawn chrome around the field needs, and its
  /// timing matters. `text_area` rebuilds the wrap inside the call, so
  /// after a call `rows()` is the CURRENT text at the current width. The
  /// auto-grow height that same call chose was sized from the cache as it
  /// stood on entry, one frame behind -- so on the frame the text or width
  /// changes, `rows()` leads the field, and from the next frame the two
  /// agree. A box sized from the value read after last frame's call
  /// therefore always matches the field inside it.
  ///
  /// Before the first `text_area` call nothing has wrapped yet and this is
  /// 1, the same floor auto-grow sizes to.
  size_t rows() const {
    return std::max<size_t>(1, layout_cache.line_count());
  }

  /// `rows()` under the configured cap (`with_max_lines`, or 1 for a
  /// single-line field; no cap when max_lines is 0). This is the exact
  /// arithmetic `with_auto_grow` sizes the field with, so chrome built on
  /// it cannot disagree with the field by a row.
  size_t capped_rows() const {
    return area_config.max_lines > 0 ? std::min(rows(), area_config.max_lines)
                                     : rows();
  }

  /// Get visible line count (for viewport calculations)
  size_t visible_lines(float viewport_height) const {
    if (area_config.line_height <= 0)
      return 1;
    return static_cast<size_t>(viewport_height / area_config.line_height);
  }

  /// Ensure cursor is visible by adjusting scroll offset.
  /// `row` is a VISUAL row and `total_rows` the wrapped line count: with
  /// wrapping on, one source line can be several rows and scrolling by source
  /// rows leaves the caret off-screen.
  void ensure_cursor_visible_at_row(size_t row, float viewport_height,
                                    size_t total_rows) {
    const float lh = area_config.line_height;
    float cursor_y = static_cast<float>(row) * lh;

    if (cursor_y < scroll_offset_y)
      scroll_offset_y = cursor_y;
    if (cursor_y + lh > scroll_offset_y + viewport_height)
      scroll_offset_y = cursor_y + lh - viewport_height;

    const float max_scroll =
        std::max(0.f, static_cast<float>(total_rows) * lh - viewport_height);
    scroll_offset_y = std::max(0.f, std::min(scroll_offset_y, max_scroll));
  }

  /// Ensure cursor is visible by adjusting scroll offset
  void ensure_cursor_visible(float viewport_height) {
    auto pos = cursor_position_rc();
    float cursor_y = static_cast<float>(pos.row) * area_config.line_height;

    // Scroll up if cursor is above viewport
    if (cursor_y < scroll_offset_y) {
      scroll_offset_y = cursor_y;
    }

    // Scroll down if cursor is below viewport
    float cursor_bottom = cursor_y + area_config.line_height;
    if (cursor_bottom > scroll_offset_y + viewport_height) {
      scroll_offset_y = cursor_bottom - viewport_height;
    }

    // Clamp scroll to valid range
    float max_scroll = std::max(0.f, static_cast<float>(line_count()) *
                                             area_config.line_height -
                                         viewport_height);
    scroll_offset_y = std::max(0.f, std::min(scroll_offset_y, max_scroll));
  }
};

/// Default alias for simple std::string-based text area
using HasTextAreaState = HasTextAreaStateT<StringStorage>;

} // namespace text_input
} // namespace afterhours
