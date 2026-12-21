#pragma once

#include "../../animation/instant.h"
#include "../../clipboard.h"
#include "../../input_system.h"
#include "../../../core/key_codes.h"
#include "../text_selection.h"
#include "../text_units.h"
#include "../ui_collection.h"
#include "concepts.h"
#include "line_index.h"
#include "state.h"
#include "text_area_state.h"
#include <cctype>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace afterhours {
namespace text_input {

// Canonical definition lives in ui/text_selection.h; selection geometry needs
// it and must not depend on the editing module.
using afterhours::ui::utf8_char_length;
using afterhours::ui::is_valid_utf8;
using afterhours::ui::sanitize_utf8;

namespace detail {

// Editing exists once for the storage the library ships. A single-line
// field and a text area were two instantiations of every operation below,
// because the area is a different type from the state it derives from, and
// a screen with both paid for both. The default state now goes through a
// non-template core per operation, which is also the body a compiled core
// would move; the template it calls stays, because a gap buffer or a rope
// is a real thing to want and TextStorage is how a game asks for one.
template <typename State>
constexpr bool default_input_state =
    std::is_base_of_v<HasTextInputState, std::remove_reference_t<State>>;
template <typename State>
constexpr bool default_area_state =
    std::is_base_of_v<HasTextAreaState, std::remove_reference_t<State>>;

} // namespace detail


// Get number of bytes in a UTF-8 character starting at pos
// Find start of previous UTF-8 character
inline size_t utf8_prev_char_start(const std::string &str, size_t pos) {
  if (pos == 0 || str.empty())
    return 0;
  size_t p = pos - 1;
  while (p > 0 && (static_cast<unsigned char>(str[p]) & 0xC0) == 0x80)
    p--;
  return p;
}

// Decode a single UTF-8 character at pos into a Unicode codepoint.
// Returns 0 on invalid/incomplete sequences.
inline int utf8_to_codepoint(const std::string &str, size_t pos) {
  if (pos >= str.size()) return 0;
  size_t len = utf8_char_length(str, pos);
  if (pos + len > str.size()) return 0;
  auto b = [&](size_t i) -> unsigned char {
    return static_cast<unsigned char>(str[pos + i]);
  };
  if (len == 1) return b(0);
  if (len == 2) {
    if ((b(1) & 0xC0) != 0x80) return 0;
    return ((b(0) & 0x1F) << 6) | (b(1) & 0x3F);
  }
  if (len == 3) {
    if ((b(1) & 0xC0) != 0x80 || (b(2) & 0xC0) != 0x80) return 0;
    return ((b(0) & 0x0F) << 12) | ((b(1) & 0x3F) << 6) | (b(2) & 0x3F);
  }
  if (len == 4) {
    if ((b(1) & 0xC0) != 0x80 || (b(2) & 0xC0) != 0x80 ||
        (b(3) & 0xC0) != 0x80)
      return 0;
    return ((b(0) & 0x07) << 18) | ((b(1) & 0x3F) << 12) |
           ((b(2) & 0x3F) << 6) | (b(3) & 0x3F);
  }
  return 0;
}

// Encode Unicode codepoint to UTF-8
inline std::string codepoint_to_utf8(int cp) {
  std::string r;
  if (cp < 0)
    return r;
  if (cp < 0x80) {
    r += static_cast<char>(cp);
  } else if (cp < 0x800) {
    r += static_cast<char>(0xC0 | ((cp >> 6) & 0x1F));
    r += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    r += static_cast<char>(0xE0 | ((cp >> 12) & 0x0F));
    r += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    r += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x110000) {
    r += static_cast<char>(0xF0 | ((cp >> 18) & 0x07));
    r += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    r += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    r += static_cast<char>(0x80 | (cp & 0x3F));
  }
  return r;
}

// Convert between UTF-8 byte offsets (the state model) and codepoint
// offsets (the masked display model). Invalid lengths count as one byte, and
// both helpers clamp instead of walking past the end of the string.
inline size_t byte_offset_for_codepoint(const std::string &text,
                                        size_t codepoint_index) {
  size_t offset = 0;
  for (size_t cp = 0; cp < codepoint_index && offset < text.size(); ++cp) {
    size_t len = utf8_char_length(text, offset);
    if (len == 0)
      len = 1;
    offset = std::min(offset + len, text.size());
  }
  return offset;
}

inline size_t codepoint_index_for_byte_offset(const std::string &text,
                                              size_t byte_offset) {
  size_t offset = 0;
  size_t codepoints = 0;
  const size_t limit = std::min(byte_offset, text.size());
  while (offset < limit) {
    size_t len = utf8_char_length(text, offset);
    if (len == 0)
      len = 1;
    offset = std::min(offset + len, text.size());
    ++codepoints;
  }
  return codepoints;
}

// Delete the selected range and collapse cursor to selection start.
namespace detail {

template <typename State> bool delete_selection_impl(State &s) {
  if (!s.has_selection()) return false;
  size_t start = s.selection_start();
  size_t len = s.selection_end() - start;
  s.storage.erase(start, len);
  s.cursor_position = start;
  s.clear_selection();
  s.changed_since = true;
  return true;
}

inline bool delete_selection_core(HasTextInputState &s) {
  return delete_selection_impl(s);
}

} // namespace detail

inline bool delete_selection(AnyTextInputState auto &s) {
  if constexpr (detail::default_input_state<decltype(s)>)
    return detail::delete_selection_core(s);
  else
    return detail::delete_selection_impl(s);
}

// True for a codepoint that is a control character, not text: C0, DEL, and C1.
// The shared guard for anything arriving from outside -- a CHAR event, the
// clipboard, an app calling insert_char. macOS sends DEL (0x7F) for Backspace
// through the char queue, which without this inserts a blank glyph.
inline bool is_control_codepoint(int codepoint) {
  return (codepoint < 32 && codepoint != '\t') || codepoint == 0x7F ||
         (codepoint >= 0x80 && codepoint <= 0x9F);
}

// Insert codepoint at cursor, returns true if inserted
namespace detail {

template <typename State> bool insert_char_impl(State &s, int codepoint) {
  if (is_control_codepoint(codepoint))
    return false;
  std::string utf8 = codepoint_to_utf8(codepoint);
  if (utf8.empty())
    return false;
  if (s.max_length > 0 && s.text_size() + utf8.size() > s.max_length)
    return false;
  // Clamp before inserting. The cursor can legitimately outlive the text it
  // indexed -- a host that shortens the bound string between frames, a click
  // measured against something longer -- and std::string::insert throws rather
  // than clamping, which takes the whole process down over a keystroke.
  if (s.cursor_position > s.storage.size()) s.cursor_position = s.storage.size();
  s.storage.insert(s.cursor_position, utf8);
  s.cursor_position += utf8.size();
  s.changed_since = true;
  return true;
}

inline bool insert_char_core(HasTextInputState &s, int codepoint) {
  return insert_char_impl(s, codepoint);
}

} // namespace detail

inline bool insert_char(AnyTextInputState auto &s, int codepoint) {
  if constexpr (detail::default_input_state<decltype(s)>)
    return detail::insert_char_core(s, codepoint);
  else
    return detail::insert_char_impl(s, codepoint);
}

/// The host replaced the bound text between frames (per-frame normalization
/// like uppercase/digits-only, or a different string bound to the same
/// field). Keep the caret where it was (clamped, snapped off a codepoint
/// middle) instead of yanking it to the end, and drop the selection and undo
/// history: both index text that no longer exists, and undo would resurrect
/// the pre-replacement text.
namespace detail {

template <typename State>
void replace_text_externally_impl(State &s, const std::string &text) {
  s.storage.clear();
  s.storage.insert(0, sanitize_utf8(text));
  s.cursor_position = std::min(s.cursor_position, s.text_size());
  const std::string stored = s.text();
  if (s.cursor_position > 0 && s.cursor_position < stored.size() &&
      (static_cast<unsigned char>(stored[s.cursor_position]) & 0xC0) == 0x80)
    s.cursor_position = utf8_prev_char_start(stored, s.cursor_position);
  s.clear_selection();
  s.undo_stack.clear();
  s.undo_index = 0;
  if constexpr (AnyTextAreaState<State>)
    s.rebuild_line_index();
}

// Two cores where the area genuinely does more, here rebuilding its line
// index. Everywhere the area does the same thing as a field, there is one.
inline void replace_text_externally_core(HasTextInputState &s,
                                         const std::string &text) {
  replace_text_externally_impl(s, text);
}

inline void replace_text_externally_core(HasTextAreaState &s,
                                         const std::string &text) {
  replace_text_externally_impl(s, text);
}

} // namespace detail

template <typename State>
inline void replace_text_externally(State &s, const std::string &text) {
  if constexpr (detail::default_area_state<State> ||
                detail::default_input_state<State>)
    detail::replace_text_externally_core(s, text);
  else
    detail::replace_text_externally_impl(s, text);
}

// Delete char before cursor (backspace)
namespace detail {

template <typename State> bool delete_before_cursor_impl(State &s) {
  if (s.cursor_position == 0 || s.text_size() == 0)
    return false;
  std::string txt = s.text();
  size_t prev = ui::prev_grapheme_start(txt, s.cursor_position);
  s.storage.erase(prev, s.cursor_position - prev);
  s.cursor_position = prev;
  s.changed_since = true;
  return true;
}

inline bool delete_before_cursor_core(HasTextInputState &s) {
  return delete_before_cursor_impl(s);
}

} // namespace detail

inline bool delete_before_cursor(AnyTextInputState auto &s) {
  if constexpr (detail::default_input_state<decltype(s)>)
    return detail::delete_before_cursor_core(s);
  else
    return detail::delete_before_cursor_impl(s);
}

// Delete char at cursor (delete key)
namespace detail {

template <typename State> bool delete_at_cursor_impl(State &s) {
  if (s.cursor_position >= s.text_size())
    return false;
  std::string txt = s.text();
  s.storage.erase(s.cursor_position,
                  ui::next_grapheme_end(txt, s.cursor_position) -
                      s.cursor_position);
  s.changed_since = true;
  return true;
}

inline bool delete_at_cursor_core(HasTextInputState &s) {
  return delete_at_cursor_impl(s);
}

} // namespace detail

inline bool delete_at_cursor(AnyTextInputState auto &s) {
  if constexpr (detail::default_input_state<decltype(s)>)
    return detail::delete_at_cursor_core(s);
  else
    return detail::delete_at_cursor_impl(s);
}

// Move cursor left by one UTF-8 char
namespace detail {

template <typename State> void move_cursor_left_impl(State &s) {
  if (s.cursor_position > 0)
    s.cursor_position = ui::prev_grapheme_start(s.text(), s.cursor_position);
}

inline void move_cursor_left_core(HasTextInputState &s) {
  move_cursor_left_impl(s);
}

} // namespace detail

inline void move_cursor_left(AnyTextInputState auto &s) {
  if constexpr (detail::default_input_state<decltype(s)>)
    detail::move_cursor_left_core(s);
  else
    detail::move_cursor_left_impl(s);
}

// Move cursor right by one UTF-8 char
namespace detail {

template <typename State> void move_cursor_right_impl(State &s) {
  if (s.cursor_position < s.text_size())
    s.cursor_position = ui::next_grapheme_end(s.text(), s.cursor_position);
}

inline void move_cursor_right_core(HasTextInputState &s) {
  move_cursor_right_impl(s);
}

} // namespace detail

inline void move_cursor_right(AnyTextInputState auto &s) {
  if constexpr (detail::default_input_state<decltype(s)>)
    detail::move_cursor_right_core(s);
  else
    detail::move_cursor_right_impl(s);
}

// Update blink timer, returns true if cursor visible
namespace detail {

template <typename State> bool update_blink_impl(State &s, float dt) {
  if (motion::is_instant())
    return true;
  s.cursor_blink_timer += dt;
  if (s.cursor_blink_timer >= s.cursor_blink_rate * 2.0f)
    s.cursor_blink_timer = 0.0f;
  return s.cursor_blink_timer < s.cursor_blink_rate;
}

inline bool update_blink_core(HasTextInputState &s, float dt) {
  return update_blink_impl(s, dt);
}

} // namespace detail

inline bool update_blink(AnyTextInputState auto &s, float dt) {
  if constexpr (detail::default_input_state<decltype(s)>)
    return detail::update_blink_core(s, dt);
  else
    return detail::update_blink_impl(s, dt);
}

namespace detail {

template <typename State> void reset_blink_impl(State &s) {
  s.cursor_blink_timer = 0.0f;
}

inline void reset_blink_core(HasTextInputState &s) {
  reset_blink_impl(s);
}

} // namespace detail

inline void reset_blink(AnyTextInputState auto &s) {
  if constexpr (detail::default_input_state<decltype(s)>)
    detail::reset_blink_core(s);
  else
    detail::reset_blink_impl(s);
}

// Enhanced CJK detection with more precise Unicode range checking
inline bool contains_cjk(const std::string &text) {
  if (text.empty()) {
    return false;
  }

  // Check for UTF-8 multi-byte sequences that indicate CJK
  for (size_t i = 0; i < text.length(); ++i) {
    unsigned char byte = static_cast<unsigned char>(text[i]);

    if (byte >= 0xE0) {
      // This is a 3+ byte UTF-8 sequence, likely CJK
      // For more accuracy, we could decode the full UTF-8 sequence
      // and check specific Unicode ranges, but this is sufficient
      // for our current needs and avoids complex UTF-8 decoding
      return true;
    }
  }
  return false;
}

inline bool is_word_separator(char c) {
  return !ui::text_selection::is_word_char(c);
}

inline size_t find_word_start(std::string_view text, size_t pos,
                              ui::text_selection::WordPolicy policy =
                                  ui::text_selection::WordPolicy::Prose) {
  return ui::text_selection::find_word_start(text, pos, policy);
}

inline size_t find_word_end(std::string_view text, size_t pos,
                            ui::text_selection::WordPolicy policy =
                                ui::text_selection::WordPolicy::Prose) {
  return ui::text_selection::find_word_end(text, pos, policy);
}

inline std::pair<size_t, size_t> select_word_at(
    std::string_view text, size_t pos,
    ui::text_selection::WordPolicy policy =
        ui::text_selection::WordPolicy::Prose) {
  return ui::text_selection::select_word_at(text, pos, policy);
}

// Move cursor left by one word
namespace detail {

template <typename State> void move_cursor_word_left_impl(State &s) {
  s.cursor_position = find_word_start(s.text(), s.cursor_position);
}

inline void move_cursor_word_left_core(HasTextInputState &s) {
  move_cursor_word_left_impl(s);
}

} // namespace detail

inline void move_cursor_word_left(AnyTextInputState auto &s) {
  if constexpr (detail::default_input_state<decltype(s)>)
    detail::move_cursor_word_left_core(s);
  else
    detail::move_cursor_word_left_impl(s);
}

// Move cursor right by one word
namespace detail {

template <typename State> void move_cursor_word_right_impl(State &s) {
  s.cursor_position = find_word_end(s.text(), s.cursor_position);
}

inline void move_cursor_word_right_core(HasTextInputState &s) {
  move_cursor_word_right_impl(s);
}

} // namespace detail

inline void move_cursor_word_right(AnyTextInputState auto &s) {
  if constexpr (detail::default_input_state<decltype(s)>)
    detail::move_cursor_word_right_core(s);
  else
    detail::move_cursor_word_right_impl(s);
}

// Delete word before cursor (Ctrl+Backspace / Alt+Backspace)
namespace detail {

template <typename State> bool delete_word_before_cursor_impl(State &s) {
  if (s.cursor_position == 0 || s.text_size() == 0)
    return false;
  size_t ws = find_word_start(s.text(), s.cursor_position);
  s.storage.erase(ws, s.cursor_position - ws);
  s.cursor_position = ws;
  s.changed_since = true;
  return true;
}

inline bool delete_word_before_cursor_core(HasTextInputState &s) {
  return delete_word_before_cursor_impl(s);
}

} // namespace detail

inline bool delete_word_before_cursor(AnyTextInputState auto &s) {
  if constexpr (detail::default_input_state<decltype(s)>)
    return detail::delete_word_before_cursor_core(s);
  else
    return detail::delete_word_before_cursor_impl(s);
}

// Delete word after cursor (Ctrl+Delete / Alt+Delete)
namespace detail {

template <typename State> bool delete_word_after_cursor_impl(State &s) {
  if (s.cursor_position >= s.text_size())
    return false;
  size_t we = find_word_end(s.text(), s.cursor_position);
  s.storage.erase(s.cursor_position, we - s.cursor_position);
  s.changed_since = true;
  return true;
}

inline bool delete_word_after_cursor_core(HasTextInputState &s) {
  return delete_word_after_cursor_impl(s);
}

} // namespace detail

inline bool delete_word_after_cursor(AnyTextInputState auto &s) {
  if constexpr (detail::default_input_state<decltype(s)>)
    return detail::delete_word_after_cursor_core(s);
  else
    return detail::delete_word_after_cursor_impl(s);
}

/// Start of the source line containing pos: one past the previous newline.
/// "Line" is the paragraph throughout this section, not the visual row --
/// Cmd+Backspace in a wrapped area deletes more than the row on screen,
/// which matches the editors that wrap without reflowing paragraphs. A
/// single-line field is one line, so its line start is 0.
inline size_t find_line_start(std::string_view text, size_t pos) {
  pos = std::min(pos, text.size());
  if (pos == 0)
    return 0;
  const size_t nl = text.rfind('\n', pos - 1);
  return nl == std::string_view::npos ? 0 : nl + 1;
}

/// End of the source line containing pos: the next newline, or text end.
inline size_t find_line_end(std::string_view text, size_t pos) {
  pos = std::min(pos, text.size());
  const size_t nl = text.find('\n', pos);
  return nl == std::string_view::npos ? text.size() : nl;
}

// Delete from cursor to the start of its line (macOS Cmd+Backspace).
namespace detail {

template <typename State> bool delete_to_line_start_impl(State &s) {
  const size_t start = find_line_start(s.text(), s.cursor_position);
  if (start == s.cursor_position)
    return false;
  s.storage.erase(start, s.cursor_position - start);
  s.cursor_position = start;
  s.changed_since = true;
  return true;
}

inline bool delete_to_line_start_core(HasTextInputState &s) {
  return delete_to_line_start_impl(s);
}

} // namespace detail

inline bool delete_to_line_start(AnyTextInputState auto &s) {
  if constexpr (detail::default_input_state<decltype(s)>)
    return detail::delete_to_line_start_core(s);
  else
    return detail::delete_to_line_start_impl(s);
}

// Delete from cursor to the end of its line (macOS Ctrl+K). The newline
// itself is not consumed, matching deleteToEndOfLine.
namespace detail {

template <typename State> bool delete_to_line_end_impl(State &s) {
  const size_t end = find_line_end(s.text(), s.cursor_position);
  if (end == s.cursor_position)
    return false;
  s.storage.erase(s.cursor_position, end - s.cursor_position);
  s.changed_since = true;
  return true;
}

inline bool delete_to_line_end_core(HasTextInputState &s) {
  return delete_to_line_end_impl(s);
}

} // namespace detail

inline bool delete_to_line_end(AnyTextInputState auto &s) {
  if constexpr (detail::default_input_state<decltype(s)>)
    return detail::delete_to_line_end_core(s);
  else
    return detail::delete_to_line_end_impl(s);
}

// ============ Multiline Text Area Utilities ============

/// Insert a newline at cursor position.
/// Returns true if newline was inserted.
/// Respects max_lines limit if set in area_config.
namespace detail {

template <typename State> bool insert_newline_impl(State &s) {
  // Check max_lines limit
  if (s.area_config.max_lines > 0 &&
      s.line_count() >= s.area_config.max_lines) {
    return false;
  }

  // Insert newline character
  s.storage.insert(s.cursor_position, "\n");
  s.cursor_position += 1;
  s.changed_since = true;

  // Rebuild line index after inserting newline
  s.rebuild_line_index();

  // Reset preferred column for up/down navigation
  s.preferred_column = 0;

  return true;
}

inline bool insert_newline_core(HasTextAreaState &s) {
  return insert_newline_impl(s);
}

} // namespace detail

inline bool insert_newline(AnyTextAreaState auto &s) {
  if constexpr (detail::default_area_state<decltype(s)>)
    return detail::insert_newline_core(s);
  else
    return detail::insert_newline_impl(s);
}

/// Move cursor up one line, preserving column position.
/// Uses preferred_column to maintain horizontal position across lines.
namespace detail {

template <typename State> void move_cursor_up_impl(State &s) {
  auto pos = s.cursor_position_rc();

  // Can't move up if on first line
  if (pos.row == 0)
    return;

  // On first up/down, set preferred column to current column
  if (s.preferred_column == 0 || s.preferred_column < pos.column) {
    s.preferred_column = pos.column;
  }

  // Move to previous row, clamping column to line length
  size_t target_row = pos.row - 1;
  size_t target_col = s.line_index.clamp_column(target_row, s.preferred_column);
  s.cursor_position = s.line_index.position_to_offset(target_row, target_col);
}

inline void move_cursor_up_core(HasTextAreaState &s) {
  move_cursor_up_impl(s);
}

} // namespace detail

inline void move_cursor_up(AnyTextAreaState auto &s) {
  if constexpr (detail::default_area_state<decltype(s)>)
    detail::move_cursor_up_core(s);
  else
    detail::move_cursor_up_impl(s);
}

/// Move cursor down one line, preserving column position.
/// Uses preferred_column to maintain horizontal position across lines.
namespace detail {

template <typename State> void move_cursor_down_impl(State &s) {
  auto pos = s.cursor_position_rc();

  // Can't move down if on last line
  if (pos.row >= s.line_count() - 1)
    return;

  // On first up/down, set preferred column to current column
  if (s.preferred_column == 0 || s.preferred_column < pos.column) {
    s.preferred_column = pos.column;
  }

  // Move to next row, clamping column to line length
  size_t target_row = pos.row + 1;
  size_t target_col = s.line_index.clamp_column(target_row, s.preferred_column);
  s.cursor_position = s.line_index.position_to_offset(target_row, target_col);
}

inline void move_cursor_down_core(HasTextAreaState &s) {
  move_cursor_down_impl(s);
}

} // namespace detail

inline void move_cursor_down(AnyTextAreaState auto &s) {
  if constexpr (detail::default_area_state<decltype(s)>)
    detail::move_cursor_down_core(s);
  else
    detail::move_cursor_down_impl(s);
}

/// Move the cursor one VISUAL row, keeping its x position.
/// `delta` is -1 for up, +1 for down. Columns are useless across a wrap --
/// proportional glyphs mean column 8 of one row is not under column 8 of the
/// next -- so this preserves the pixel x and picks the nearest byte to it,
/// which is what a caret dragged straight up the screen should land on.
namespace detail {

template <typename State>
void move_cursor_visual_row_impl(State &s, int delta, ViewMeasureRef measure) {
  const auto &cache = s.layout_cache;
  if (cache.line_count() == 0)
    return;

  const size_t row = cache.line_at_offset(s.cursor_position);
  if (delta < 0 && row == 0)
    return;
  if (delta > 0 && row + 1 >= cache.line_count())
    return;
  const size_t target = static_cast<size_t>(static_cast<int>(row) + delta);

  const std::string text = s.text();
  const std::string cur = cache.line_text(text, row);
  const size_t col = std::min(cache.column_at_offset(s.cursor_position),
                              cur.size());
  const float want_x = measure(std::string_view(cur).substr(0, col));

  const std::string dst = cache.line_text(text, target);
  size_t best = 0;
  float best_dist = std::abs(want_x);
  for (size_t i = 0; i < dst.size();) {
    const size_t len = utf8_char_length(dst, i);
    const size_t next = i + (len > 0 ? len : 1);
    const float dist =
        std::abs(want_x - measure(std::string_view(dst).substr(0, next)));
    if (dist < best_dist) {
      best_dist = dist;
      best = next;
    }
    i = next;
  }
  s.cursor_position = cache.line(target).source_offset + best;
}

inline void move_cursor_visual_row_core(HasTextAreaState &s, int delta,
                                        ViewMeasureRef measure) {
  move_cursor_visual_row_impl(s, delta, measure);
}

} // namespace detail

template <typename MeasureFn>
inline void move_cursor_visual_row(AnyTextAreaState auto &s, int delta,
                                   MeasureFn &&measure) {
  if constexpr (detail::default_area_state<decltype(s)>)
    detail::move_cursor_visual_row_core(s, delta, measure);
  else
    detail::move_cursor_visual_row_impl(s, delta, measure);
}

/// Move cursor to the start of the current line.
namespace detail {

template <typename State> void move_to_line_start_impl(State &s) {
  auto pos = s.cursor_position_rc();
  s.cursor_position = s.line_index.line_start(pos.row);
  s.preferred_column = 0;
}

inline void move_to_line_start_core(HasTextAreaState &s) {
  move_to_line_start_impl(s);
}

} // namespace detail

inline void move_to_line_start(AnyTextAreaState auto &s) {
  if constexpr (detail::default_area_state<decltype(s)>)
    detail::move_to_line_start_core(s);
  else
    detail::move_to_line_start_impl(s);
}

/// Move cursor to the end of the current line.
namespace detail {

template <typename State> void move_to_line_end_impl(State &s) {
  auto pos = s.cursor_position_rc();
  s.cursor_position = s.line_index.line_end(pos.row);
  s.preferred_column = s.line_index.line_length(pos.row);
}

inline void move_to_line_end_core(HasTextAreaState &s) {
  move_to_line_end_impl(s);
}

} // namespace detail

inline void move_to_line_end(AnyTextAreaState auto &s) {
  if constexpr (detail::default_area_state<decltype(s)>)
    detail::move_to_line_end_core(s);
  else
    detail::move_to_line_end_impl(s);
}

/// Home/End on the VISUAL line, which is where the eye expects them: on a
/// wrapped paragraph the source-line versions above jump to the far end of the
/// whole paragraph instead of the end of the row you are looking at.
namespace detail {

template <typename State> void move_to_visual_line_start_impl(State &s) {
  const auto &cache = s.layout_cache;
  if (cache.line_count() == 0)
    return move_to_line_start(s);
  s.cursor_position = cache.line(cache.line_at_offset(s.cursor_position))
                          .source_offset;
  s.preferred_column = 0;
}

inline void move_to_visual_line_start_core(HasTextAreaState &s) {
  move_to_visual_line_start_impl(s);
}

} // namespace detail

inline void move_to_visual_line_start(AnyTextAreaState auto &s) {
  if constexpr (detail::default_area_state<decltype(s)>)
    detail::move_to_visual_line_start_core(s);
  else
    detail::move_to_visual_line_start_impl(s);
}

namespace detail {

template <typename State> void move_to_visual_line_end_impl(State &s) {
  const auto &cache = s.layout_cache;
  if (cache.line_count() == 0)
    return move_to_line_end(s);
  const auto &l = cache.line(cache.line_at_offset(s.cursor_position));
  s.cursor_position = std::min(l.end_offset(), s.text_size());
  s.preferred_column = l.length;
}

inline void move_to_visual_line_end_core(HasTextAreaState &s) {
  move_to_visual_line_end_impl(s);
}

} // namespace detail

inline void move_to_visual_line_end(AnyTextAreaState auto &s) {
  if constexpr (detail::default_area_state<decltype(s)>)
    detail::move_to_visual_line_end_core(s);
  else
    detail::move_to_visual_line_end_impl(s);
}

/// Reset preferred column when moving left/right.
/// Call this after move_cursor_left/right to reset up/down behavior.
namespace detail {

template <typename State> void reset_preferred_column_impl(State &s) {
  s.preferred_column = 0;
}

inline void reset_preferred_column_core(HasTextAreaState &s) {
  reset_preferred_column_impl(s);
}

} // namespace detail

inline void reset_preferred_column(AnyTextAreaState auto &s) {
  if constexpr (detail::default_area_state<decltype(s)>)
    detail::reset_preferred_column_core(s);
  else
    detail::reset_preferred_column_impl(s);
}

/// Delete character before cursor (backspace) for text area.
/// Also rebuilds line index if a newline was deleted.
namespace detail {

template <typename State> bool delete_before_cursor_multiline_impl(State &s) {
  if (s.cursor_position == 0 || s.text_size() == 0)
    return false;

  std::string txt = s.text();
  size_t prev = ui::prev_grapheme_start(txt, s.cursor_position);

  // Check if we're deleting a newline
  bool deleting_newline = (txt[prev] == '\n');

  s.storage.erase(prev, s.cursor_position - prev);
  s.cursor_position = prev;
  s.changed_since = true;

  // Rebuild line index if we deleted a newline
  if (deleting_newline) {
    s.rebuild_line_index();
  }

  s.preferred_column = 0;
  return true;
}

inline bool delete_before_cursor_multiline_core(HasTextAreaState &s) {
  return delete_before_cursor_multiline_impl(s);
}

} // namespace detail

inline bool delete_before_cursor_multiline(AnyTextAreaState auto &s) {
  if constexpr (detail::default_area_state<decltype(s)>)
    return detail::delete_before_cursor_multiline_core(s);
  else
    return detail::delete_before_cursor_multiline_impl(s);
}

/// Delete character at cursor (delete key) for text area.
/// Also rebuilds line index if a newline was deleted.
namespace detail {

template <typename State> bool delete_at_cursor_multiline_impl(State &s) {
  if (s.cursor_position >= s.text_size())
    return false;

  std::string txt = s.text();

  // Check if we're deleting a newline
  bool deleting_newline = (txt[s.cursor_position] == '\n');

  s.storage.erase(s.cursor_position,
                  ui::next_grapheme_end(txt, s.cursor_position) -
                      s.cursor_position);
  s.changed_since = true;

  // Rebuild line index if we deleted a newline
  if (deleting_newline) {
    s.rebuild_line_index();
  }

  s.preferred_column = 0;
  return true;
}

inline bool delete_at_cursor_multiline_core(HasTextAreaState &s) {
  return delete_at_cursor_multiline_impl(s);
}

} // namespace detail

inline bool delete_at_cursor_multiline(AnyTextAreaState auto &s) {
  if constexpr (detail::default_area_state<decltype(s)>)
    return detail::delete_at_cursor_multiline_core(s);
  else
    return detail::delete_at_cursor_multiline_impl(s);
}

/// Both widgets keep their state on the OUTER entity and hang their pointer
/// listeners off the inner field, which is its child. A listener that asks its
/// own entity for the state therefore finds nothing and returns without doing
/// anything -- which is why click-to-position silently did nothing in either
/// widget. Walk up one level rather than keeping a second copy on the field.
template <typename StateT> inline StateT *state_for_field(Entity &field) {
  if (field.has<StateT>())
    return &field.get<StateT>();
  if (!field.has<ui::UIComponent>())
    return nullptr;
  OptEntity parent =
      ui::UICollectionHolder::getEntityForID(field.get<ui::UIComponent>().parent);
  if (parent.has_value() && parent.asE().template has<StateT>())
    return &parent.asE().template get<StateT>();
  return nullptr;
}

/// A pasted newline breaks the line in a multiline field. In a single-line one
/// there is nowhere to put it, so it is dropped rather than inserted as a
/// control byte.
template <typename State> inline void insert_newline_if_multiline(State &s) {
  if constexpr (AnyTextAreaState<State>)
    insert_newline(s);
}

/// The one paste loop, shared by the widgets and EditCommand::Paste.
/// Multiline fields keep line breaks and tabs; single-line fields map each
/// break (CRLF counts once) and each tab to one space, so pasting two lines
/// cannot join the words around the break. Other controls stay dropped via
/// insert_char.
namespace detail {

template <typename State>
void insert_pasted_text_impl(State &s, const std::string &clip) {
  std::string sanitized;
  const std::string &text =
      is_valid_utf8(clip) ? clip : (sanitized = sanitize_utf8(clip));
  for (size_t i = 0; i < text.size();) {
    const int cp = utf8_to_codepoint(text, i);
    const size_t len = utf8_char_length(text, i);
    i += len > 0 ? len : 1;
    if (cp == '\r') {
      if (i < text.size() && text[i] == '\n')
        continue; // CRLF: the \n below is the one break
    }
    const bool is_break = cp == '\n' || cp == '\r';
    if constexpr (AnyTextAreaState<State>) {
      if (s.area_config.single_line) {
        if (is_break || cp == '\t')
          insert_char(s, ' ');
        else
          insert_char(s, cp);
      } else if (is_break)
        insert_newline(s);
      else
        insert_char(s, cp);
    } else {
      if (is_break || cp == '\t')
        insert_char(s, ' ');
      else
        insert_char(s, cp);
    }
  }
}

inline void insert_pasted_text_core(HasTextInputState &s,
                                    const std::string &clip) {
  insert_pasted_text_impl(s, clip);
}

inline void insert_pasted_text_core(HasTextAreaState &s,
                                    const std::string &clip) {
  insert_pasted_text_impl(s, clip);
}

} // namespace detail

template <typename State>
inline void insert_pasted_text(State &s, const std::string &clip) {
  if constexpr (detail::default_area_state<State> ||
                detail::default_input_state<State>)
    detail::insert_pasted_text_core(s, clip);
  else
    detail::insert_pasted_text_impl(s, clip);
}

inline const auto &default_text_chord_table() {
  using KeyChord = input::KeyChord;
  constexpr uint8_t SHIFT = KeyChord::MOD_SHIFT;
#if defined(__APPLE__)
  constexpr uint8_t PRIMARY = KeyChord::MOD_SUPER;
  constexpr uint8_t WORD = KeyChord::MOD_ALT;
#else
  constexpr uint8_t PRIMARY = KeyChord::MOD_CTRL;
  constexpr uint8_t WORD = KeyChord::MOD_CTRL;
#endif
  static const std::pair<std::string_view, std::vector<KeyChord>> table[] = {
      {"TextBackspace", {KeyChord{keys::BACKSPACE, 0}}},
      {"TextDelete", {KeyChord{keys::DELETE_KEY, 0}}},
      {"TextCopy", {KeyChord{keys::C, PRIMARY}}},
      {"TextCut", {KeyChord{keys::X, PRIMARY}}},
      {"TextPaste", {KeyChord{keys::V, PRIMARY}}},
      {"TextUndo", {KeyChord{keys::Z, PRIMARY}}},
      {"TextSelectAll", {KeyChord{keys::A, PRIMARY}}},
      {"TextRedo", {KeyChord{keys::Z, static_cast<uint8_t>(PRIMARY | SHIFT)}
#if !defined(__APPLE__)
                    ,
                    KeyChord{keys::Y, PRIMARY}
#endif
                    }},
      {"TextDeleteWordBack", {KeyChord{keys::BACKSPACE, WORD}}},
      {"TextDeleteWordForward", {KeyChord{keys::DELETE_KEY, WORD}}},
      {"TextWordLeft", {KeyChord{keys::LEFT, WORD}}},
      {"TextWordRight", {KeyChord{keys::RIGHT, WORD}}},
      {"TextSelectLeft", {KeyChord{keys::LEFT, SHIFT}}},
      {"TextSelectRight", {KeyChord{keys::RIGHT, SHIFT}}},
#if defined(__APPLE__)
      {"TextHome", {KeyChord{keys::HOME, 0}, KeyChord{keys::LEFT, PRIMARY},
                    KeyChord{keys::A, KeyChord::MOD_CTRL}}},
      {"TextEnd", {KeyChord{keys::END, 0}, KeyChord{keys::RIGHT, PRIMARY},
                   KeyChord{keys::E, KeyChord::MOD_CTRL}}},
      {"TextDeleteLineBack", {KeyChord{keys::BACKSPACE, PRIMARY}}},
      {"TextDeleteLineForward", {KeyChord{keys::K, KeyChord::MOD_CTRL}}},
#else
      {"TextHome", {KeyChord{keys::HOME, 0}}},
      {"TextEnd", {KeyChord{keys::END, 0}}},
      {"TextDeleteLineBack",
       {KeyChord{keys::BACKSPACE,
                 static_cast<uint8_t>(KeyChord::MOD_CTRL | SHIFT)}}},
#endif
  };
  return table;
}

inline bool has_default_text_chord(std::string_view name) {
  for (const auto &[entry_name, chords] : default_text_chord_table())
    if (entry_name == name)
      return !chords.empty();
  return false;
}

inline bool default_text_chord_pressed(std::string_view name, bool repeat) {
  const uint8_t mods = input::get_current_modifiers();
  for (const auto &[entry_name, chords] : default_text_chord_table()) {
    if (entry_name != name) continue;
    for (const auto &chord : chords)
      if (chord.required_modifiers == mods &&
          (repeat ? input::is_key_pressed_repeat(chord.key)
                  : input::is_key_pressed(chord.key)))
        return true;
  }
  return false;
}

// Host action if the enum carries `name`, else the library default chord.
template <typename InputAction>
inline bool text_action_pressed(auto &ctx, std::string_view name,
                                bool repeat = false) {
  if (const auto value = magic_enum::enum_cast<InputAction>(name))
    return repeat ? ctx.pressed_or_repeat(*value) : ctx.pressed(*value);
  return default_text_chord_pressed(name, repeat);
}

/// Falls back to library defaults for actions the host enum lacks.
namespace detail {

template <typename Ctx, typename State>
bool handle_clipboard_and_undo_impl(Ctx &ctx, State &s, bool editable) {
  using InputAction = typename std::remove_reference_t<Ctx>::value_type;
  bool changed = false;

  if (editable) {
    if (text_action_pressed<InputAction>(ctx, "TextUndo")) {
      s.undo();
      reset_blink(s);
      changed = true;
    }
    if (text_action_pressed<InputAction>(ctx, "TextRedo")) {
      s.redo();
      reset_blink(s);
      changed = true;
    }
  }

  if (!s.copy_disabled &&
      text_action_pressed<InputAction>(ctx, "TextCopy") && s.has_selection())
    clipboard::set_text(s.selected_text());

  if (editable) {
    if (!s.cut_disabled &&
        text_action_pressed<InputAction>(ctx, "TextCut") && s.has_selection()) {
      s.push_undo_snapshot();
      clipboard::set_text(s.selected_text());
      delete_selection(s);
      reset_blink(s);
      changed = true;
    }
    if (!s.paste_disabled &&
        text_action_pressed<InputAction>(ctx, "TextPaste")) {
      const std::string clip = clipboard::get_text();
      if (!clip.empty()) {
        s.push_undo_snapshot();
        if (s.has_selection())
          delete_selection(s);
        insert_pasted_text(s, clip);
        s.clear_selection();
        reset_blink(s);
        changed = true;
      }
    }
  }

  if (text_action_pressed<InputAction>(ctx, "TextSelectAll")) {
    s.selection_anchor = 0;
    s.cursor_position = s.text_size();
    reset_blink(s);
  }
  return changed;
}

// Still templated on the context, whose action enum is item 39's to erase,
// and still two cores, because a paste breaks lines in one and not the
// other.
template <typename Ctx>
bool handle_clipboard_and_undo_core(Ctx &ctx, HasTextInputState &s,
                                    bool editable) {
  return handle_clipboard_and_undo_impl(ctx, s, editable);
}

template <typename Ctx>
bool handle_clipboard_and_undo_core(Ctx &ctx, HasTextAreaState &s,
                                    bool editable) {
  return handle_clipboard_and_undo_impl(ctx, s, editable);
}

} // namespace detail

template <typename Ctx, typename State>
inline bool handle_clipboard_and_undo(Ctx &ctx, State &s, bool editable) {
  if constexpr (detail::default_area_state<State> ||
                detail::default_input_state<State>)
    return detail::handle_clipboard_and_undo_core(ctx, s, editable);
  else
    return detail::handle_clipboard_and_undo_impl(ctx, s, editable);
}

/// An editing operation an app can send imperatively -- from a menu item, a
/// toolbar button, or its own key handling -- instead of waiting for the
/// widget to see a key. The responder counterpart to the bound actions: a
/// command runs the same code path the key does, undo snapshot included.
enum class EditCommand {
  DeleteBack,
  DeleteForward,
  DeleteWordBack,
  DeleteWordForward,
  DeleteLineBack,
  DeleteLineForward,
  SelectAll,
  Copy,
  Cut,
  Paste,
  Undo,
  Redo,
};

/// Run one EditCommand against a state. Deletions take the selection when
/// there is one, like the keys do. Mutations are refused while readonly, and
/// Copy, Cut, and Paste are refused when the field disables them. Copy and
/// SelectAll are not mutations.
/// Returns true if the command did
/// something (for Paste: the clipboard was non-empty; for Copy: there was
/// a selection to copy).
namespace detail {

template <typename State> bool apply_edit_command_impl(State &s, EditCommand cmd) {
  const bool mutation = cmd != EditCommand::Copy && cmd != EditCommand::SelectAll;
  if (mutation && s.readonly)
    return false;
  if ((cmd == EditCommand::Copy && s.copy_disabled) ||
      (cmd == EditCommand::Cut && s.cut_disabled) ||
      (cmd == EditCommand::Paste && s.paste_disabled))
    return false;

  switch (cmd) {
  case EditCommand::SelectAll:
    s.selection_anchor = 0;
    s.cursor_position = s.text_size();
    reset_blink(s);
    return true;
  case EditCommand::Copy:
    if (!s.has_selection())
      return false;
    clipboard::set_text(s.selected_text());
    return true;
  case EditCommand::Cut: {
    if (!s.has_selection())
      return false;
    s.push_undo_snapshot();
    clipboard::set_text(s.selected_text());
    const bool did = delete_selection(s);
    reset_blink(s);
    return did;
  }
  case EditCommand::Paste: {
    const std::string clip = clipboard::get_text();
    if (clip.empty())
      return false;
    s.push_undo_snapshot();
    if (s.has_selection())
      delete_selection(s);
    insert_pasted_text(s, clip);
    s.clear_selection();
    reset_blink(s);
    return true;
  }
  case EditCommand::Undo:
    return s.undo();
  case EditCommand::Redo:
    return s.redo();
  case EditCommand::DeleteBack:
  case EditCommand::DeleteForward:
  case EditCommand::DeleteWordBack:
  case EditCommand::DeleteWordForward:
  case EditCommand::DeleteLineBack:
  case EditCommand::DeleteLineForward: {
    s.push_undo_snapshot();
    bool did = false;
    if (s.has_selection()) {
      did = delete_selection(s);
    } else if (cmd == EditCommand::DeleteBack) {
      did = delete_before_cursor(s);
    } else if (cmd == EditCommand::DeleteForward) {
      did = delete_at_cursor(s);
    } else if (cmd == EditCommand::DeleteWordBack) {
      did = delete_word_before_cursor(s);
    } else if (cmd == EditCommand::DeleteWordForward) {
      did = delete_word_after_cursor(s);
    } else if (cmd == EditCommand::DeleteLineBack) {
      did = delete_to_line_start(s);
    } else {
      did = delete_to_line_end(s);
    }
    if (did)
      reset_blink(s);
    return did;
  }
  }
  return false;
}

inline bool apply_edit_command_core(HasTextInputState &s, EditCommand cmd) {
  return apply_edit_command_impl(s, cmd);
}

inline bool apply_edit_command_core(HasTextAreaState &s, EditCommand cmd) {
  return apply_edit_command_impl(s, cmd);
}

} // namespace detail

inline bool apply_edit_command(AnyTextInputState auto &s, EditCommand cmd) {
  if constexpr (detail::default_area_state<decltype(s)> ||
                detail::default_input_state<decltype(s)>)
    return detail::apply_edit_command_core(s, cmd);
  else
    return detail::apply_edit_command_impl(s, cmd);
}

/// Dispatch a command onto whichever text state an entity carries -- the
/// single-line field's or the text area's. A text area's line index is
/// rebuilt after a mutation, as its widget does. False when the entity has
/// no text state, or the command did nothing. An app with a focused entity
/// (ctx.focus_id) sends menu/toolbar edits through here.
inline bool apply_edit_command_to_entity(Entity &entity, EditCommand cmd) {
  if (entity.has<HasTextAreaState>()) {
    auto &s = entity.get<HasTextAreaState>();
    const bool did = apply_edit_command(s, cmd);
    if (did)
      s.rebuild_line_index();
    return did;
  }
  if (entity.has<HasTextInputState>())
    return apply_edit_command(entity.get<HasTextInputState>(), cmd);
  return false;
}


} // namespace text_input
} // namespace afterhours
