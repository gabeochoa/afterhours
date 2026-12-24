#pragma once

#include "../text_units.h"
#include "state.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

namespace afterhours {
namespace text_input {

/// The set / focus / select door for one single-line text field.
///
/// A field that exists can already be focused through the entity it
/// returned, but that is a frame late for the case that needs it most:
/// Cmd+F opens a find field and the keystroke that should land in it is
/// already queued, so focusing after the widget call means the field
/// builds unfocused, paints no caret, and misses that frame's input.
/// Reaching into HasTextInputState for a selection has the same shape,
/// plus byte offsets that may sit inside a grapheme.
///
/// A controller is the caller-owned half instead. Requests wait here until
/// the field next builds -- including its first build -- and the widget
/// consumes them before it measures, paints or reads input. Each request
/// runs once: leaving a controller attached does not keep stealing focus,
/// and a field that is not built this frame does not lose what was asked.
///
/// ```cpp
/// TextInputController find;
/// // Wherever Cmd+F is handled, before the field exists if need be:
/// find.set_text(last_query).request_focus().select_all();
/// // Every frame the field is shown:
/// text_input(ctx, mk(parent), query, find, config);
/// ```
///
/// Offsets are UTF-8 byte offsets, the state model the caret already uses.
/// They are clamped to the text and snapped down to a grapheme boundary,
/// so a caller holding an offset from older text cannot park the caret
/// inside a character. `set_text` is a host replacement, not a user edit:
/// the bound string takes the sanitized text, the widget does not report a
/// change, selection and undo from the old text go with it, and a selection
/// asked for in the same batch is applied to the new text.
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

  /// Focus at the next build, keeping the caret and selection the field
  /// already has unless this batch also asks for a selection. That is the
  /// difference from Tab, which selects everything: a caller reopening a
  /// field says `select_all()` when everything is what they mean. A
  /// disabled field drops the request rather than focusing whenever it
  /// happens to be enabled again.
  TextInputController &request_focus() {
    pending_.focus = true;
    return *this;
  }

  TextInputController &select_all() {
    pending_.selection = Selection{.all = true};
    return *this;
  }

  /// Select from `anchor` to `cursor`; the direction is kept, so the caret
  /// end is the end that moves when the selection is extended. Equal
  /// offsets are a caret. Selecting does not take focus on its own.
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

  // The widget's half: everything asked for since the last build, once.
  Pending take_pending() {
    Pending out = std::move(pending_);
    pending_ = Pending{};
    return out;
  }

private:
  Pending pending_;
};

namespace detail {

// The last grapheme boundary at or before `offset`. prev_grapheme_start
// answers a different question -- at a boundary it walks to the grapheme
// before it -- so a caret already in the right place would move.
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
