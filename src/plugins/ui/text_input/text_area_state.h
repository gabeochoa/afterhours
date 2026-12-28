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

  /// Get number of lines in the text
  size_t line_count() const { return line_index.line_count(); }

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

  // Breathing room the caret keeps from either edge, the same margin the
  // single-line field uses, so the two widgets feel like one.
  static constexpr float HORIZONTAL_SCROLL_MARGIN = 4.f;

  /// Furthest the field may scroll sideways: the widest row plus the
  /// caret's margin, because a caret at the very end of that row still
  /// has to be visible rather than flush against the clip.
  static float max_scroll_x(float viewport_width, float content_width) {
    return std::max(0.f, content_width + HORIZONTAL_SCROLL_MARGIN -
                             viewport_width);
  }

  void clamp_scroll_x(float viewport_width, float content_width) {
    this->scroll_offset_x =
        std::clamp(this->scroll_offset_x, 0.f,
                   max_scroll_x(viewport_width, content_width));
  }

  /// Scroll sideways just enough to show a caret at `caret_x` pixels
  /// into its row. A caret already on screen moves nothing, so wheel
  /// scrolling away from it is not undone by the next frame -- the
  /// caller only asks after the caret or the layout actually changed.
  void ensure_cursor_visible_x(float caret_x, float viewport_width,
                               float content_width) {
    if (caret_x - this->scroll_offset_x >
        viewport_width - HORIZONTAL_SCROLL_MARGIN)
      this->scroll_offset_x =
          caret_x - viewport_width + HORIZONTAL_SCROLL_MARGIN;
    if (caret_x - this->scroll_offset_x < HORIZONTAL_SCROLL_MARGIN)
      this->scroll_offset_x = caret_x - HORIZONTAL_SCROLL_MARGIN;
    clamp_scroll_x(viewport_width, content_width);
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
