#pragma once

#include "../../../ecs.h"
#include "concepts.h"
#include "storage.h"
#include "text_layout.h"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace afterhours {
namespace text_input {

/// How a field behaves when it is showing more than one row. Refreshed from
/// the widget config every frame, so it is the last text_area call's opinion
/// rather than a second place to configure one.
struct TextAreaConfig {
  float line_height = 20.f; // Pixels per line
  bool word_wrap = true;    // Enable word wrapping
  size_t max_lines = 0;     // Maximum number of lines (0 = unlimited)
  bool single_line = false; // Enter submits; pasted breaks become spaces
};

// What text_area last built, for whoever paints around it. Refreshed every
// multiline build, in resolved pixels from the field's own rect. glyph_origin is
// byte 0 as drawn this frame, scroll included; height is what the field
// will take for the text it just wrapped, which leads an auto-growing
// box by the frame auto-grow lags.
struct TextAreaGeometry {
  float glyph_origin_x = 0.f;
  float glyph_origin_y = 0.f;
  float line_height = 0.f;
  size_t visual_rows = 1;
  size_t capped_rows = 1;
  float content_height = 0.f;
  float height = 0.f;
  float viewport_width = 0.f;
  bool laid_out = false;
};

// The state of a text field, whichever widget is drawing it this frame --
// templated on storage backend. Use HasTextInputState for default
// std::string storage, HasTextInputStateT<YourStorage> for custom backends
// (gap buffer, rope).
//
// There were two of these, HasTextInputState and a HasTextAreaState derived
// from it, and the derivation bought nothing: an ECS component's identity is
// its type, so a field that had been a text_input did not have the component
// text_area looked for. Growing a composer from one line to several was a
// rewrite of every integration point that touched the state -- the submit
// listener, the history walk, set_field, Escape, refocus, the test hook --
// and the app that did it anyway kept a shadow copy of one state beside the
// other. So the multiline fields live here and `multiline` says which widget
// last drew the field. That costs a single-line field 216 bytes of empty
// vectors and caches (144 -> 360, no allocation until something wraps text)
// and keeps every field spelling both widgets and their callers already use,
// which a side component or an optional would have broken to save it.
template <TextStorage Storage = StringStorage>
struct HasTextInputStateT : BaseComponent {
  Storage storage;
  size_t cursor_position = 0; // Byte position in UTF-8 string
  bool changed_since = false;
  bool is_focused = false;
  bool was_focused = false; // Previous frame's focus state (for detecting transitions)
  bool readonly = false;  // Focus/select OK, mutations blocked
  bool disabled = false;  // Focus blocked, no interaction at all
  bool masked = false;    // Display is masked; clicks map via codepoints
  bool copy_disabled = false;  // Copy refused (opt-in; masking alone is not)
  bool cut_disabled = false;
  bool paste_disabled = false;
  bool escape_blurs = true;
  size_t max_length = 256; // Codepoints typing/paste may reach (0 = unlimited)
  // Which widget drew this field last. Runtime, not a type, because that is
  // the whole point: paste has to know whether a break is a break or a space
  // this frame, and a concept cannot tell it.
  bool multiline = false;
  // Whether max_length is still the one the widget gave it (256 single-line,
  // unlimited multiline). A caller who set their own keeps it across a
  // switch; see set_multiline.
  bool max_length_is_default = true;
  // The cap the widget config last claimed, if it claimed one. Removing
  // with_max_length from a config has to hand the cap back to the shape's
  // default, while a config that never claimed one must not overwrite a
  // cap the caller set on the state itself.
  std::optional<size_t> config_max_length;
  float cursor_blink_timer = 0.f;  // Current timer value
  float cursor_blink_rate = 0.53f; // Seconds per half-cycle (configurable)

  // Selection: when set, text between selection_anchor and cursor_position
  // is selected. The anchor is the fixed end; cursor moves the other end.
  std::optional<size_t> selection_anchor;

  // Multi-click tracking for double/triple click word/line selection
  float last_click_time = -1.f;
  size_t last_click_pos = 0;
  int click_count = 0;

  // Horizontal scroll offset for text that exceeds field width
  float scroll_offset_x = 0.f;

  // The multiline half. Untouched by text_input beyond the line index an
  // external replacement rebuilds, and still here when a field comes back
  // to text_area, so its scroll and preferred column are where it left them.
  LineIndex line_index;         // Row/column mapping
  TextLayoutCache layout_cache; // Word wrap cache
  float scroll_offset_y = 0.f;
  size_t preferred_column = 0; // For Up/Down preserving column
  uint64_t last_layout_version = 0;
  std::optional<size_t> last_scroll_cursor_position;
  uint64_t last_scroll_layout_version = 0;
  TextAreaConfig area_config;

  // The font the field last rendered with. Listeners have to measure text to
  // turn a click into an offset, and they run long after the frame that
  // installed them -- so the measurement inputs live here, not in a capture.
  std::string render_font_name;
  float render_font_size = 0.f;
  // The renderer's text inset for the line divs, refreshed with the font:
  // the caret, the bands and a click all need it and none can see the theme.
  float render_text_inset_x = 0.f;
  TextAreaGeometry built_geometry;
  [[nodiscard]] const TextAreaGeometry &geometry() const {
    return built_geometry;
  }

  // Undo/redo snapshot stack
  struct Snapshot {
    std::string text;
    size_t cursor;
  };
  std::vector<Snapshot> undo_stack;
  size_t undo_index = 0;
  static constexpr size_t MAX_UNDO = 50;

  void push_undo_snapshot() {
    std::string t = text();
    if (!undo_stack.empty() && undo_index > 0 &&
        undo_stack[undo_index - 1].text == t)
      return;
    if (undo_index < undo_stack.size())
      undo_stack.resize(undo_index);
    undo_stack.push_back({t, cursor_position});
    if (undo_stack.size() > MAX_UNDO)
      undo_stack.erase(undo_stack.begin());
    undo_index = undo_stack.size();
  }

  bool undo() {
    if (undo_index == 0) return false;
    if (undo_index == undo_stack.size()) {
      push_undo_snapshot();
      undo_index--;
    }
    undo_index--;
    auto &snap = undo_stack[undo_index];
    storage.clear();
    storage.insert(0, snap.text);
    cursor_position = std::min(snap.cursor, storage.size());
    clear_selection();
    changed_since = true;
    return true;
  }

  bool redo() {
    if (undo_index + 1 >= undo_stack.size()) return false;
    undo_index++;
    auto &snap = undo_stack[undo_index];
    storage.clear();
    storage.insert(0, snap.text);
    cursor_position = std::min(snap.cursor, storage.size());
    clear_selection();
    changed_since = true;
    return true;
  }

  HasTextInputStateT() = default;
  explicit HasTextInputStateT(const std::string &initial_text,
                              size_t max_len = 256, float blink_rate = 0.53f)
      : storage(initial_text), cursor_position(initial_text.size()),
        max_length(max_len), max_length_is_default(max_len == 256),
        cursor_blink_rate(blink_rate) {
    rebuild_line_index();
  }

  // The other widget is drawing this field now. Text, caret, selection, undo
  // and both scroll offsets are untouched -- a composer that grows keeps the
  // draft and the selection in it, and one that shrinks back keeps the line
  // breaks, which a single-line field clips rather than edits away.
  //
  // The length cap is the one thing that has to move: 256 codepoints is a
  // single-line field's default and no composer at all, so a state created
  // by text_input would silently stop accepting typing the moment it grew.
  // Only a cap still sitting at the old widget's default is swapped, so a
  // caller who set their own -- including unlimited on a single-line field --
  // keeps it.
  void set_multiline(bool now_multiline) {
    if (multiline == now_multiline)
      return;
    const size_t was_default = multiline ? 0 : 256;
    if (max_length_is_default && max_length == was_default)
      max_length = now_multiline ? 0 : 256;
    else
      max_length_is_default = false;
    multiline = now_multiline;
    if (multiline) {
      rebuild_line_index();
      // The caret may be rows below where this field last scrolled to, or
      // nowhere it has ever been: let the widget bring it into view rather
      // than believing a scroll from the other shape of field.
      last_scroll_cursor_position.reset();
    }
  }

  // A configured cap wins every frame it is present, in either shape.
  // An absent one claims nothing, unless it was present last frame, in
  // which case the shape's default comes back.
  void apply_config_max_length(std::optional<size_t> configured) {
    if (configured) {
      max_length = *configured;
      max_length_is_default = false;
    } else if (config_max_length) {
      max_length = multiline ? 0 : 256;
      max_length_is_default = true;
    }
    config_max_length = configured;
  }

  /// Rebuild line index from current text
  void rebuild_line_index() {
    line_index.rebuild(flattened());
    last_layout_version++;
  }

  bool needs_layout_rebuild(uint64_t current_version) const {
    return last_layout_version != current_version;
  }

  /// Get current row/column from cursor position
  LineIndex::Position cursor_position_rc() const {
    return line_index.offset_to_position(cursor_position);
  }

  /// Source lines: hard breaks only, so a paragraph wrapped onto five
  /// rows is still one.
  size_t line_count() const { return line_index.line_count(); }

  /// Visual rows the text last wrapped to, hard breaks and soft wraps
  /// both. After a text_area call this is the current text at the current
  /// width; the auto-grow height that call chose lagged a frame, so on a
  /// change rows() leads the field and from the next frame they agree.
  /// Before the first call nothing has wrapped and this is 1.
  size_t rows() const {
    return std::max<size_t>(1, layout_cache.line_count());
  }

  /// rows() under the configured cap (with_max_lines, or 1 single-line;
  /// no cap when max_lines is 0) -- the exact arithmetic auto-grow uses,
  /// so chrome built on it cannot disagree with the field by a row.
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

  // Room the caret keeps from either edge, as the single-line field has.
  static constexpr float HORIZONTAL_SCROLL_MARGIN = 4.f;
  static float max_scroll_x(float viewport_width, float content_width) {
    return std::max(0.f, content_width + HORIZONTAL_SCROLL_MARGIN -
                             viewport_width);
  }
  void clamp_scroll_x(float viewport_width, float content_width) {
    scroll_offset_x = std::clamp(
        scroll_offset_x, 0.f, max_scroll_x(viewport_width, content_width));
  }
  /// Scroll sideways just enough to show a caret. Callers ask after the
  /// caret or layout changed, so a wheel scroll away isn't undone.
  void ensure_cursor_visible_x(float caret_x, float viewport_width,
                               float content_width) {
    if (caret_x - scroll_offset_x > viewport_width - HORIZONTAL_SCROLL_MARGIN)
      scroll_offset_x = caret_x - viewport_width + HORIZONTAL_SCROLL_MARGIN;
    if (caret_x - scroll_offset_x < HORIZONTAL_SCROLL_MARGIN)
      scroll_offset_x = caret_x - HORIZONTAL_SCROLL_MARGIN;
    clamp_scroll_x(viewport_width, content_width);
  }

  /// Ensure cursor is visible by adjusting scroll offset
  void ensure_cursor_visible(float viewport_height) {
    auto pos = cursor_position_rc();
    float cursor_y = static_cast<float>(pos.row) * area_config.line_height;

    if (cursor_y < scroll_offset_y)
      scroll_offset_y = cursor_y;

    float cursor_bottom = cursor_y + area_config.line_height;
    if (cursor_bottom > scroll_offset_y + viewport_height)
      scroll_offset_y = cursor_bottom - viewport_height;

    float max_scroll = std::max(0.f, static_cast<float>(line_count()) *
                                             area_config.line_height -
                                         viewport_height);
    scroll_offset_y = std::max(0.f, std::min(scroll_offset_y, max_scroll));
  }

  // A copy of the whole document. Prefer flattened() for a contiguous look
  // and storage.for_each_chunk / substr when the document is large.
  std::string text() const { return std::string(storage.flattened()); }
  std::string_view flattened() const { return storage.flattened(); }
  size_t text_size() const { return storage.size(); }

  bool has_selection() const {
    return selection_anchor.has_value() &&
           *selection_anchor != cursor_position;
  }
  size_t selection_start() const {
    if (!selection_anchor) return cursor_position;
    return std::min(*selection_anchor, cursor_position);
  }
  size_t selection_end() const {
    if (!selection_anchor) return cursor_position;
    return std::max(*selection_anchor, cursor_position);
  }
  std::string selected_text() const {
    if (!has_selection()) return "";
    return storage.substr(selection_start(),
                          selection_end() - selection_start());
  }
  void clear_selection() { selection_anchor.reset(); }
};

// Default alias for simple std::string-based text input
using HasTextInputState = HasTextInputStateT<StringStorage>;

// Submit state for text_input/text_area, on the field's root entity:
// `submitted` is set on the frame Enter submits (the same frame on_submit
// fires) and cleared at the start of that entity's next widget call, so a
// a system can still read it via the entity after the widget call. The
// caller doesn't have to: ElementResult::submitted() copies this one flag
// on the way out, so the component stays the single source.
struct IsSubmittable : BaseComponent {
  bool submitted = false;
};

// Listener for text input events (character typing)
struct HasTextInputListener : BaseComponent {
  std::function<void(Entity &, const std::string &)> on_change;
  std::function<void(Entity &)> on_submit; // Called on Enter key

  HasTextInputListener(
      std::function<void(Entity &, const std::string &)> change_cb = nullptr,
      std::function<void(Entity &)> submit_cb = nullptr)
      : on_change(std::move(change_cb)), on_submit(std::move(submit_cb)) {}
};

} // namespace text_input
} // namespace afterhours
