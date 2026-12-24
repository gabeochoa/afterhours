#pragma once

#include "edit_keys.h"
#include "state.h"

namespace afterhours {
namespace text_input {

using RawTextEdit = HasTextInputState;

inline bool raw_text_cursor_visible(const RawTextEdit &s) {
  return s.cursor_blink_timer < s.cursor_blink_rate;
}

// Blink plus shared edit; pure motion does not count.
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
