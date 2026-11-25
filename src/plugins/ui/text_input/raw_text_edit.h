#pragma once

#include "edit_keys.h"
#include "state.h"

namespace afterhours {
namespace text_input {

using RawTextEdit = HasTextInputState;

inline bool raw_text_cursor_visible(const RawTextEdit &s) {
  return s.cursor_blink_timer < s.cursor_blink_rate;
}

// Advance the caret blink, then run one frame of line editing from `keys`.
// The editing itself is detail::update_line_edit_from_keys -- the same code
// edit_line_from_keys runs -- so the raw field and a hand-drawn field share
// chords, ordering, and changed-reporting. Returns true when an edit
// command or a typed char changed something (pure cursor motion does not
// count, as before).
inline bool update_raw_text_edit(RawTextEdit &s, float dt,
                                 const LineEditKeys &keys) {
  update_blink(s, dt);
  return detail::update_line_edit_from_keys(s, keys);
}

inline bool update_raw_text_edit(RawTextEdit &s, float dt) {
  return update_raw_text_edit(s, dt, default_line_edit_keys());
}

} // namespace text_input
} // namespace afterhours
