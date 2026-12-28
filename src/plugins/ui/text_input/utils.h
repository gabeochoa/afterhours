#pragma once

#include "../../animation/instant.h"
#include "../../clipboard.h"
#include "../../input_system.h"
#include "../../../core/key_codes.h"
#include "../entity_management.h"
#include "../../../mouse_edges.h"
#include "../text_selection.h"
#include "../text_units.h"
#include "../ui_collection.h"
#include "concepts.h"
#include "line_index.h"
#include "state.h"
#include "text_area_state.h"
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace afterhours {
namespace text_input {

// Canonical definition lives in ui/text_selection.h; selection geometry needs
// it and must not depend on the editing module.
using afterhours::ui::utf8_char_length;
using afterhours::ui::is_valid_utf8;
using afterhours::ui::sanitize_utf8;

namespace detail {
// The inner field both widgets build, from one call site. mk() hashes where
// it was called, so text_input's mk(entity, 0) and text_area's were two
// entities: a field that grew lost its focus to a child nobody was drawing
// any more, and kept the other widget's listeners on the one that was.
inline ui::imm::EntityParent text_field_pair(Entity &entity) {
  return ui::imm::mk(entity, 0);
}
} // namespace detail


// Get number of bytes in a UTF-8 character starting at pos
// Find start of previous UTF-8 character
inline size_t utf8_prev_char_start(std::string_view str, size_t pos) {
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
inline bool delete_selection(AnyTextInputState auto &s) {
  if (!s.has_selection()) return false;
  size_t start = s.selection_start();
  size_t len = s.selection_end() - start;
  s.storage.erase(start, len);
  s.cursor_position = start;
  s.clear_selection();
  s.changed_since = true;
  return true;
}

// True for a codepoint that is a control character, not text: C0, DEL, and C1.
// The shared guard for anything arriving from outside -- a CHAR event, the
// clipboard, an app calling insert_char. macOS sends DEL (0x7F) for Backspace
// through the char queue, which without this inserts a blank glyph.
inline bool is_control_codepoint(int codepoint) {
  return (codepoint < 32 && codepoint != '\t') || codepoint == 0x7F ||
         (codepoint >= 0x80 && codepoint <= 0x9F);
}

// Is the field full, in codepoints? Bytes answer it cheaply most of the
// time -- a text with fewer bytes than the limit can't have more
// codepoints -- so pasting into a large field doesn't recount it per
// character until it's actually near the limit.
inline bool at_max_length(AnyTextInputState auto &s) {
  if (s.max_length == 0 || s.text_size() < s.max_length)
    return false;
  return ui::unicode::codepoint_count(s.flattened()) >= s.max_length;
}

// Insert codepoint at cursor, returns true if inserted
inline bool insert_char(AnyTextInputState auto &s, int codepoint) {
  if (is_control_codepoint(codepoint))
    return false;
  std::string utf8 = codepoint_to_utf8(codepoint);
  if (utf8.empty())
    return false;
  if (at_max_length(s))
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

/// Where a host replacement leaves the caret. Mirrors the config's
/// `imm::CaretOnReplace`; this header doesn't include ComponentConfig, and a
/// hand-drawn field shouldn't have to either.
enum class CaretPlacement { Keep, End };

/// The host replaced the bound text between frames (per-frame normalization
/// like uppercase/digits-only, or a different string bound to the same
/// field). By default the caret stays where it was (clamped, snapped off a
/// codepoint middle) instead of being yanked to the end, because that's what
/// normalization needs: the user is in the middle of that text.
///
/// `CaretPlacement::End` is for the other common host, the one that rebinds a
/// whole draft the user didn't type here. Its field was often created empty,
/// so a kept caret is 0 and the next keystrokes go in front of the draft
/// rather than continuing it (#615 measured " againmine"). Either way the
/// selection and undo history go: both index text that no longer exists, and
/// undo would resurrect the pre-replacement text.
template <typename State>
inline void replace_text_externally(State &s, const std::string &text,
                                    CaretPlacement placement =
                                        CaretPlacement::Keep) {
  s.storage.clear();
  s.storage.insert(0, sanitize_utf8(text));
  s.cursor_position = placement == CaretPlacement::End
                          ? s.text_size()
                          : std::min(s.cursor_position, s.text_size());
  const std::string_view stored = s.flattened();
  // Snapped to a grapheme, not just a codepoint: a host that shortens
  // the text under a flag emoji shouldn't leave the caret inside it.
  if (s.cursor_position > 0 && s.cursor_position < stored.size() &&
      ui::next_grapheme_end(stored, ui::prev_grapheme_start(
                                        stored, s.cursor_position)) >
          s.cursor_position)
    s.cursor_position = ui::prev_grapheme_start(stored, s.cursor_position);
  s.clear_selection();
  s.undo_stack.clear();
  s.undo_index = 0;
  if constexpr (AnyTextAreaState<State>) {
    s.rebuild_line_index();
    // A host draft is usually longer than the field. The scroll offset still
    // points at the old text, and the widget only re-derives it when the
    // caret or the layout version moves -- both just did, but preferred_column
    // still remembers a column from text that's gone, so the first Up or Down
    // would jump sideways.
    s.preferred_column = 0;
    s.last_scroll_cursor_position.reset();
  }
}

// Delete char before cursor (backspace)
inline bool delete_before_cursor(AnyTextInputState auto &s) {
  if (s.cursor_position == 0 || s.text_size() == 0)
    return false;
  const std::string_view txt = s.flattened();
  size_t prev = ui::prev_grapheme_start(txt, s.cursor_position);
  s.storage.erase(prev, s.cursor_position - prev);
  s.cursor_position = prev;
  s.changed_since = true;
  return true;
}

// Delete char at cursor (delete key)
inline bool delete_at_cursor(AnyTextInputState auto &s) {
  if (s.cursor_position >= s.text_size())
    return false;
  const std::string_view txt = s.flattened();
  s.storage.erase(s.cursor_position,
                  ui::next_grapheme_end(txt, s.cursor_position) -
                      s.cursor_position);
  s.changed_since = true;
  return true;
}

// Move cursor left by one UTF-8 char
inline void move_cursor_left(AnyTextInputState auto &s) {
  if (s.cursor_position > 0)
    s.cursor_position = ui::prev_grapheme_start(s.flattened(), s.cursor_position);
}

// Move cursor right by one UTF-8 char
inline void move_cursor_right(AnyTextInputState auto &s) {
  if (s.cursor_position < s.text_size())
    s.cursor_position = ui::next_grapheme_end(s.flattened(), s.cursor_position);
}

// Update blink timer, returns true if cursor visible
inline bool update_blink(AnyTextInputState auto &s, float dt) {
  if (motion::is_instant())
    return true;
  s.cursor_blink_timer += dt;
  if (s.cursor_blink_timer >= s.cursor_blink_rate * 2.0f)
    s.cursor_blink_timer = 0.0f;
  return s.cursor_blink_timer < s.cursor_blink_rate;
}

inline void reset_blink(AnyTextInputState auto &s) {
  s.cursor_blink_timer = 0.0f;
}

// Does this text contain CJK? The old version said yes to any three-byte
// UTF-8 sequence, which made most of the world's scripts CJK.
inline bool contains_cjk(const std::string &text) {
  for (size_t i = 0; i < text.size();) {
    const auto d = ui::unicode::decode(text, i);
    if (ui::unicode::is_cjk(d.cp))
      return true;
    i += d.length;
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
inline void move_cursor_word_left(AnyTextInputState auto &s) {
  s.cursor_position = find_word_start(s.flattened(), s.cursor_position);
}

// Move cursor right by one word
inline void move_cursor_word_right(AnyTextInputState auto &s) {
  s.cursor_position = find_word_end(s.flattened(), s.cursor_position);
}

// Delete word before cursor (Ctrl+Backspace / Alt+Backspace)
inline bool delete_word_before_cursor(AnyTextInputState auto &s) {
  if (s.cursor_position == 0 || s.text_size() == 0)
    return false;
  size_t ws = find_word_start(s.flattened(), s.cursor_position);
  s.storage.erase(ws, s.cursor_position - ws);
  s.cursor_position = ws;
  s.changed_since = true;
  return true;
}

// Delete word after cursor (Ctrl+Delete / Alt+Delete)
inline bool delete_word_after_cursor(AnyTextInputState auto &s) {
  if (s.cursor_position >= s.text_size())
    return false;
  size_t we = find_word_end(s.flattened(), s.cursor_position);
  s.storage.erase(s.cursor_position, we - s.cursor_position);
  s.changed_since = true;
  return true;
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
inline bool delete_to_line_start(AnyTextInputState auto &s) {
  const size_t start = find_line_start(s.flattened(), s.cursor_position);
  if (start == s.cursor_position)
    return false;
  s.storage.erase(start, s.cursor_position - start);
  s.cursor_position = start;
  s.changed_since = true;
  return true;
}

// Delete from cursor to the end of its line (macOS Ctrl+K). The newline
// itself is not consumed, matching deleteToEndOfLine.
inline bool delete_to_line_end(AnyTextInputState auto &s) {
  const size_t end = find_line_end(s.flattened(), s.cursor_position);
  if (end == s.cursor_position)
    return false;
  s.storage.erase(s.cursor_position, end - s.cursor_position);
  s.changed_since = true;
  return true;
}

// ============ Multiline Text Area Utilities ============

/// Insert a newline at cursor position.
/// Returns true if newline was inserted.
/// Respects max_lines limit if set in area_config.
inline bool insert_newline(AnyTextAreaState auto &s) {
  // Check max_lines limit
  if (s.area_config.max_lines > 0 &&
      s.line_count() >= s.area_config.max_lines) {
    return false;
  }
  // A newline is a codepoint too. It used to walk straight past the limit.
  if (at_max_length(s))
    return false;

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

/// Move cursor up one line, preserving column position.
/// Uses preferred_column to maintain horizontal position across lines.
inline void move_cursor_up(AnyTextAreaState auto &s) {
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

/// Move cursor down one line, preserving column position.
/// Uses preferred_column to maintain horizontal position across lines.
inline void move_cursor_down(AnyTextAreaState auto &s) {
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

/// Move the cursor one VISUAL row, keeping its x position.
/// `delta` is -1 for up, +1 for down. Columns are useless across a wrap --
/// proportional glyphs mean column 8 of one row is not under column 8 of the
/// next -- so this preserves the pixel x and picks the nearest byte to it,
/// which is what a caret dragged straight up the screen should land on.
template <typename MeasureFn>
inline void move_cursor_visual_row(AnyTextAreaState auto &s, int delta,
                                   MeasureFn &&measure) {
  const auto &cache = s.layout_cache;
  if (cache.line_count() == 0)
    return;

  const size_t row = cache.line_at_offset(s.cursor_position);
  if (delta < 0 && row == 0)
    return;
  if (delta > 0 && row + 1 >= cache.line_count())
    return;
  const size_t target = static_cast<size_t>(static_cast<int>(row) + delta);

  const std::string_view text = s.flattened();
  const std::string cur = cache.line_text(text, row);
  const size_t col = std::min(cache.column_at_offset(s.cursor_position),
                              cur.size());
  const float want_x = measure(std::string_view(cur).substr(0, col));

  const std::string dst = cache.line_text(text, target);
  size_t best = 0;
  float best_dist = std::abs(want_x);
  for (size_t i = 0; i < dst.size();) {
    // Graphemes, or Up can park the caret inside a conjunct the
    // left/right arrows would never have stopped in.
    const size_t next = ui::next_grapheme_end(dst, i);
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

/// Move cursor to the start of the current line.
inline void move_to_line_start(AnyTextAreaState auto &s) {
  auto pos = s.cursor_position_rc();
  s.cursor_position = s.line_index.line_start(pos.row);
  s.preferred_column = 0;
}

/// Move cursor to the end of the current line.
inline void move_to_line_end(AnyTextAreaState auto &s) {
  auto pos = s.cursor_position_rc();
  s.cursor_position = s.line_index.line_end(pos.row);
  s.preferred_column = s.line_index.line_length(pos.row);
}

/// Home/End on the VISUAL line, which is where the eye expects them: on a
/// wrapped paragraph the source-line versions above jump to the far end of the
/// whole paragraph instead of the end of the row you are looking at.
inline void move_to_visual_line_start(AnyTextAreaState auto &s) {
  const auto &cache = s.layout_cache;
  if (cache.line_count() == 0)
    return move_to_line_start(s);
  s.cursor_position = cache.line(cache.line_at_offset(s.cursor_position))
                          .source_offset;
  s.preferred_column = 0;
}

inline void move_to_visual_line_end(AnyTextAreaState auto &s) {
  const auto &cache = s.layout_cache;
  if (cache.line_count() == 0)
    return move_to_line_end(s);
  const auto &l = cache.line(cache.line_at_offset(s.cursor_position));
  s.cursor_position = std::min(l.end_offset(), s.text_size());
  s.preferred_column = l.length;
}

/// Reset preferred column when moving left/right.
/// Call this after move_cursor_left/right to reset up/down behavior.
inline void reset_preferred_column(AnyTextAreaState auto &s) {
  s.preferred_column = 0;
}

/// Delete character before cursor (backspace) for text area.
/// Also rebuilds line index if a newline was deleted.
inline bool delete_before_cursor_multiline(AnyTextAreaState auto &s) {
  if (s.cursor_position == 0 || s.text_size() == 0)
    return false;

  const std::string_view txt = s.flattened();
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

/// Delete character at cursor (delete key) for text area.
/// Also rebuilds line index if a newline was deleted.
inline bool delete_at_cursor_multiline(AnyTextAreaState auto &s) {
  if (s.cursor_position >= s.text_size())
    return false;

  const std::string_view txt = s.flattened();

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
  if constexpr (AnyTextAreaState<State>) {
    if (s.multiline && !s.area_config.single_line)
      insert_newline(s);
  }
}

/// The one paste loop, shared by the widgets and EditCommand::Paste.
/// Multiline fields keep line breaks and tabs; single-line fields map each
/// break (CRLF counts once) and each tab to one space, so pasting two lines
/// cannot join the words around the break. Other controls stay dropped via
/// insert_char.
template <typename State>
inline void insert_pasted_text(State &s, const std::string &clip) {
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
      // The type cannot answer this any more -- one state serves both widgets
      // -- so the field does: a text_input that used to be a text_area maps
      // breaks to spaces again, rather than pasting lines into one row.
      if (!s.multiline || s.area_config.single_line) {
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
template <typename Ctx, typename State>
inline bool handle_clipboard_and_undo(Ctx &ctx, State &s, bool editable) {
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

/// Run one EditCommand against a state alone. Deletions take the selection
/// when there is one, like the keys do. Mutations are refused while readonly,
/// and Copy, Cut, and Paste are refused when the field disables them. Copy
/// and SelectAll are not mutations.
/// Returns true if the command did
/// something (for Paste: the clipboard was non-empty; for Copy: there was
/// a selection to copy).
///
/// This is the right call only for a field nobody binds a string to -- a
/// hand-drawn one, or a state you own outright. `text_input` and `text_area`
/// bind a `std::string`, and their init treats any state text that differs
/// from it as a host replacement: it restores the bound string and clears the
/// undo stack. A state-only edit on one of those therefore looks like it
/// worked and is gone by the next frame. Use the bound-string overload below
/// when the string is in scope, or `queue_edit_command` when it is not (a
/// native Edit menu usually knows only which entity has focus).
inline bool apply_edit_command(AnyTextInputState auto &s, EditCommand cmd) {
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
  case EditCommand::Redo: {
    // The keys reset the blink, so a menu undo must not park the caret in
    // its invisible half-cycle either.
    const bool did = cmd == EditCommand::Undo ? s.undo() : s.redo();
    if (did)
      reset_blink(s);
    return did;
  }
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

/// Run one EditCommand against a state AND the string its widget binds.
///
/// If the host rewrote `bound` since the last frame, that text wins first
/// (selection and undo index text that no longer exists, so both go). A
/// widget has already synced with its configured caret placement before
/// draining its queue, so that path never re-replaces here; a direct caller
/// gets the default, which keeps the caret. The command then runs on the
/// synced state and `bound` takes the result, so the next widget call finds
/// the two equal and keeps the caret, selection and undo stack. The line
/// index rebuilds after a mutation, whichever shape drew the field last.
template <typename State>
  requires AnyTextInputState<State>
inline bool apply_edit_command(State &s, std::string &bound,
                               EditCommand cmd) {
  if (s.text() != bound)
    replace_text_externally(s, bound);
  const bool did = apply_edit_command(s, cmd);
  if constexpr (AnyTextAreaState<State>) {
    if (did)
      s.rebuild_line_index();
  }
  bound = s.text();
  return did;
}

/// Dispatch a command onto the one text state an entity carries, whichever
/// widget drew it. False when the entity has no text state, or the command
/// did nothing. State only: on an entity a widget binds a string to, the
/// edit does not survive the next frame, so a sender without the string
/// wants `queue_edit_command`, which the widget drains itself.
inline bool apply_edit_command_to_entity(Entity &entity, EditCommand cmd) {
  if (!entity.has<HasTextInputState>())
    return false;
  auto &s = entity.get<HasTextInputState>();
  const bool did = apply_edit_command(s, cmd);
  if (did)
    s.rebuild_line_index();
  return did;
}

/// The bound-string form of the dispatch above, for a caller that has both
/// the entity and the string it passes the widget.
inline bool apply_edit_command_to_entity(Entity &entity, std::string &bound,
                                         EditCommand cmd) {
  if (!entity.has<HasTextInputState>())
    return false;
  return apply_edit_command(entity.get<HasTextInputState>(), bound, cmd);
}

// ---------------------------------------------------------------------------
// The queued sink: edits for a field whose bound string the sender can't see
// ---------------------------------------------------------------------------
//
// A native Edit menu, a toolbar in another system, an accessibility action:
// each of them knows which entity has focus, and none of them has the
// `std::string` that field's call site binds. Hanabi closed that gap in the
// app, with an ordered batch per entity that all four of its text call sites
// had to remember to apply before the widget ran (#565). The library owns the
// synchronization point, so the library should own the queue.
//
// The batch lives on the entity that carries the text state, not in a global
// map keyed by id. Entity ids recycle, and a map would happily hand a paste
// queued for a field that died to whatever field took its id next; components
// are cleared on recycle, so a queued batch cannot outlive its field.

/// EditCommands waiting for one field's next widget call, in the order they
/// were queued. Widgets drain this; apps queue through `queue_edit_command`
/// and should not need to touch it directly.
struct HasPendingEditCommands : BaseComponent {
  struct Queued {
    EditCommand command;
    std::uint64_t queued_frame;
  };
  std::vector<Queued> commands;
};

/// The entity that carries the text state for `entity`, which may be the
/// inner field focus actually sits on rather than the outer widget entity.
/// Nullptr when neither it nor its parent is a text field.
inline Entity *text_state_owner(Entity &entity) {
  if (entity.has<HasTextInputState>())
    return &entity;
  if (!entity.has<ui::UIComponent>())
    return nullptr;
  OptEntity parent = ui::UICollectionHolder::getEntityForID(
      entity.get<ui::UIComponent>().parent);
  if (parent.has_value() && parent.asE().has<HasTextInputState>())
    return &parent.asE();
  return nullptr;
}

/// Queue an edit for a text field, to run inside that field's next widget
/// call with its bound string in scope.
///
/// `entity` may be the focused inner field or the outer widget entity; both
/// resolve to the state owner. False when neither is a text field, so a menu
/// item pointed at a button reports that it did nothing instead of queueing
/// an edit nobody will ever read.
///
/// Commands run in queue order, and each one sees the text the previous one
/// left, so SelectAll then Paste replaces the field rather than appending to
/// it. They run after the widget has synced a host replacement and applied
/// this frame's config (readonly, disabled, clipboard flags), and before it
/// builds any text, so the edit is on screen the frame it lands and
/// `changed_since` reports it. A field that is disabled that frame drops its
/// batch: disabled means no interaction, and a menu paste is interaction.
///
/// A batch gets the frame it was queued in plus the one after it. The extra
/// frame is not slack for its own sake -- a native menu pick is often
/// delivered after the field already built, so the following frame is its
/// first real chance. If the field does not build in either, the batch
/// expires with one log line rather than landing in whatever screen happens
/// to show that field again minutes later. Frames are the library's frame
/// clock (`mouse_edges.h`): `graphics::end_frame()` or `end_drawing()` ends
/// one, and an app that calls neither gets one frame per `SystemManager::run`.
///
/// Queue from the thread that builds the UI. The batch is an ordinary
/// component, so this makes no more thread promises than the rest of the ECS.
inline bool queue_edit_command(Entity &entity, EditCommand cmd) {
  Entity *owner = text_state_owner(entity);
  if (!owner)
    return false;
  owner->addComponentIfMissing<HasPendingEditCommands>().commands.push_back(
      {cmd, mouse_edges::frame()});
  return true;
}

/// Queue by id, for the common case where the sender has `ctx.focus_id` and
/// nothing else. False when the id names no live entity, or no text field.
inline bool queue_edit_command(EntityID id, EditCommand cmd) {
  OptEntity entity = ui::UICollectionHolder::getEntityForID(id);
  if (!entity.has_value())
    return false;
  return queue_edit_command(entity.asE(), cmd);
}

/// Drain `entity`'s queued edits into its state and bound string. Both
/// widgets call this at their synchronization point; it is public because a
/// hand-drawn field that binds a string needs the same seam. True when at
/// least one command did something.
template <typename State>
  requires AnyTextInputState<State>
inline bool consume_queued_edit_commands(Entity &entity, State &s,
                                         std::string &bound) {
  if (!entity.has<HasPendingEditCommands>())
    return false;
  auto &pending = entity.get<HasPendingEditCommands>();
  if (pending.commands.empty())
    return false;
  // Take the batch before running any of it. Paste reads the clipboard and
  // Copy writes it, and a provider that queued another edit on the way
  // through would otherwise mutate the vector being walked.
  std::vector<HasPendingEditCommands::Queued> batch;
  batch.swap(pending.commands);

  if (s.disabled)
    return false;

  const std::uint64_t now = mouse_edges::frame();
  size_t expired = 0;
  bool did_any = false;
  for (const auto &queued : batch) {
    if (now > queued.queued_frame + 1) {
      ++expired;
      continue;
    }
    did_any = apply_edit_command(s, bound, queued.command) || did_any;
  }
  if (expired > 0)
    log_warn("text_input: dropped {} queued edit command(s) for entity {} -- "
             "the field did not build in the frame they were queued in or "
             "the one after it",
             expired, entity.id);
  return did_any;
}


} // namespace text_input
} // namespace afterhours
