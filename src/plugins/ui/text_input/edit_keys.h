#pragma once

// Text editing keys for a field the app draws itself.
//
//   if (auto cmd = text_input::edit_command_from_keys())
//     text_input::apply_edit_command(my_field_state, *cmd);
//
//   // Or the whole line edit in one call:
//   text_input::edit_line_from_keys(my_field_state);
//
// The imm text input reads these keys through the Text* names in the app's
// InputAction enum. A hand-drawn field has no widget to do that, so this reads
// this frame's keys against the same platform chords default_keymap binds
// (Option word ops and Cmd clipboard on macOS, Ctrl elsewhere) and returns the
// EditCommand they mean. Modifiers must match exactly, so Cmd+Shift+Z is Redo
// and never also Undo. Keys count on press and on key repeat.
//
// edit_line_from_keys is the per-frame update update_raw_text_edit runs --
// edit chords, typed chars, then cursor motion -- without the blink timer,
// so a hand-drawn field and the raw field cannot drift apart. Both take an
// injectable LineEditKeys so tests can drive them headlessly; the no-argument
// forms read real input. An empty LineEditKeys (no callbacks) is a no-op.

#include <cstdint>
#include <functional>
#include <optional>
#include <utility>

#include "../../ui.h"
#include "utils.h"

namespace afterhours {
namespace text_input {

// Where a line edit reads this frame's keys. is_pressed counts a press and
// its key repeats, matching the widget. Every accessor tolerates a missing
// callback, so a default-constructed LineEditKeys does nothing instead of
// throwing std::bad_function_call.
struct LineEditKeys {
  std::function<bool(int)> is_pressed;
  std::function<bool(int)> is_down;
  std::function<int()> get_char;

  bool pressed(int key) const { return is_pressed && is_pressed(key); }
  bool down(int key) const { return is_down && is_down(key); }
  int next_char() const { return get_char ? get_char() : 0; }

  // The modifier mask the chord table matches against, derived from is_down
  // exactly as input::get_current_modifiers derives it from real input.
  uint8_t modifiers() const {
    return is_down ? input::modifiers_from(is_down) : 0;
  }
};

inline LineEditKeys default_line_edit_keys() {
  LineEditKeys keys;
  keys.is_pressed = [](int key) {
    return input::is_key_pressed(key) || input::is_key_pressed_repeat(key);
  };
  keys.is_down = [](int key) { return input::is_key_down(key); };
  keys.get_char = []() { return input::get_char_pressed(); };
  return keys;
}

inline std::optional<EditCommand>
edit_command_from_keys(const LineEditKeys &keys) {
  using ui::DefaultAction;
  static const auto mapping = ui::default_keymap<DefaultAction>();
  static constexpr std::pair<DefaultAction, EditCommand> table[] = {
      {DefaultAction::TextBackspace, EditCommand::DeleteBack},
      {DefaultAction::TextDelete, EditCommand::DeleteForward},
      {DefaultAction::TextDeleteWordBack, EditCommand::DeleteWordBack},
      {DefaultAction::TextDeleteWordForward, EditCommand::DeleteWordForward},
      {DefaultAction::TextDeleteLineBack, EditCommand::DeleteLineBack},
      {DefaultAction::TextDeleteLineForward, EditCommand::DeleteLineForward},
      {DefaultAction::TextSelectAll, EditCommand::SelectAll},
      {DefaultAction::TextCopy, EditCommand::Copy},
      {DefaultAction::TextCut, EditCommand::Cut},
      {DefaultAction::TextPaste, EditCommand::Paste},
      {DefaultAction::TextUndo, EditCommand::Undo},
      {DefaultAction::TextRedo, EditCommand::Redo},
  };
  const uint8_t mods = keys.modifiers();
  for (const auto &[action, cmd] : table) {
    auto it = mapping.find(static_cast<int>(action));
    if (it == mapping.end()) continue;
    for (const auto &any : it->second) {
      const auto *chord = std::get_if<input::KeyChord>(&any);
      if (!chord || chord->required_modifiers != mods) continue;
      if (keys.pressed(chord->key))
        return cmd;
    }
  }
  return std::nullopt;
}

inline std::optional<EditCommand> edit_command_from_keys() {
  return edit_command_from_keys(default_line_edit_keys());
}

namespace detail {

// The one per-frame line-edit update, shared by edit_line_from_keys and
// update_raw_text_edit: edit chords first (the full default_keymap table,
// line deletes included), then typed chars, then cursor motion with Shift
// selection and the platform word modifier (Option on macOS, Ctrl
// elsewhere). Returns true when an edit command or a typed char changed
// something; pure cursor motion does not count here --
// edit_line_from_keys reports that on top.
inline bool update_line_edit_from_keys(HasTextInputState &s,
                                       const LineEditKeys &keys) {
  bool changed = false;

  if (auto cmd = edit_command_from_keys(keys))
    changed = apply_edit_command(s, *cmd) || changed;

  if (s.readonly) {
    while (keys.next_char() > 0) {
    }
  } else {
    for (int cp = keys.next_char(); cp > 0; cp = keys.next_char()) {
      s.push_undo_snapshot();
      if (s.has_selection()) delete_selection(s);
      if (insert_char(s, cp)) {
        s.clear_selection();
        reset_blink(s);
        changed = true;
      }
    }
  }

  const bool shift = keys.down(keys::LEFT_SHIFT) ||
                     keys.down(keys::RIGHT_SHIFT);
#if defined(__APPLE__)
  const bool word_mod = keys.down(keys::LEFT_ALT) ||
                        keys.down(keys::RIGHT_ALT);
#else
  const bool word_mod = keys.down(keys::LEFT_CONTROL) ||
                        keys.down(keys::RIGHT_CONTROL);
#endif
  auto navigate = [&](auto move) {
    if (shift) {
      if (!s.selection_anchor) s.selection_anchor = s.cursor_position;
    }
    move();
    if (!shift) s.clear_selection();
    reset_blink(s);
  };
  if (keys.pressed(keys::LEFT)) {
    navigate([&] {
      if (!shift && s.has_selection())
        s.cursor_position = s.selection_start();
      else if (word_mod)
        move_cursor_word_left(s);
      else
        move_cursor_left(s);
    });
  }
  if (keys.pressed(keys::RIGHT)) {
    navigate([&] {
      if (!shift && s.has_selection())
        s.cursor_position = s.selection_end();
      else if (word_mod)
        move_cursor_word_right(s);
      else
        move_cursor_right(s);
    });
  }
  if (keys.pressed(keys::HOME))
    navigate([&] { s.cursor_position = 0; });
  if (keys.pressed(keys::END))
    navigate([&] { s.cursor_position = s.text_size(); });

  return changed;
}

} // namespace detail

// One frame of line editing for a hand-drawn field: the same update
// update_raw_text_edit runs, minus its blink timer. Returns true when the
// text, the cursor, or the selection changed.
inline bool edit_line_from_keys(HasTextInputState &state,
                                const LineEditKeys &keys) {
  const std::string text_before = state.text();
  const size_t cursor_before = state.cursor_position;
  const std::optional<size_t> anchor_before = state.selection_anchor;
  const bool changed = detail::update_line_edit_from_keys(state, keys);
  return changed || state.text() != text_before ||
         state.cursor_position != cursor_before ||
         state.selection_anchor != anchor_before;
}

inline bool edit_line_from_keys(HasTextInputState &state) {
  return edit_line_from_keys(state, default_line_edit_keys());
}

} // namespace text_input
} // namespace afterhours
