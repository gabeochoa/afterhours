#pragma once

#include "../text_units.h"
#include "state.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace afterhours {
namespace text_input {

// Byte offsets, clamped and snapped down to graphemes; set_text is a host write.
class TextInputController {
public:
  struct Selection {
    bool all = false;
    size_t anchor = 0;
    size_t cursor = 0;
  };

  struct Pending {
    std::optional<std::string> text;
    bool focus = false;
    std::optional<Selection> selection;
  };

  TextInputController &set_text(std::string_view text) {
    pending_.text = ui::sanitize_utf8(text);
    return *this;
  }

  TextInputController &request_focus() {
    pending_.focus = true;
    return *this;
  }

  TextInputController &select_all() {
    pending_.selection = Selection{.all = true};
    return *this;
  }

  TextInputController &select(size_t anchor, size_t cursor) {
    pending_.selection =
        Selection{.all = false, .anchor = anchor, .cursor = cursor};
    return *this;
  }

  TextInputController &set_caret(size_t offset) {
    return select(offset, offset);
  }

  void clear_requests() { pending_ = Pending{}; }

  [[nodiscard]] bool has_pending_requests() const {
    return pending_.text.has_value() || pending_.focus ||
           pending_.selection.has_value();
  }

  Pending take_pending() { return std::exchange(pending_, Pending{}); }

private:
  Pending pending_;
};

namespace detail {

inline size_t snap_to_grapheme_boundary(std::string_view text, size_t offset) {
  const size_t limit = std::min(offset, text.size());
  size_t boundary = 0;
  while (boundary < limit) {
    const size_t next = ui::next_grapheme_end(text, boundary);
    if (next > limit)
      break;
    boundary = next;
  }
  return boundary;
}

inline void apply_selection_request(HasTextInputState &state,
                                    const TextInputController::Selection &what) {
  const std::string text = state.text();
  if (what.all) {
    state.selection_anchor = 0;
    state.cursor_position = text.size();
  } else {
    const size_t anchor = snap_to_grapheme_boundary(text, what.anchor);
    const size_t cursor = snap_to_grapheme_boundary(text, what.cursor);
    state.cursor_position = cursor;
    if (anchor == cursor)
      state.clear_selection();
    else
      state.selection_anchor = anchor;
  }
  state.cursor_blink_timer = 0.f;
}

} // namespace detail

} // namespace text_input
} // namespace afterhours
