#pragma once

#include "component.h"
#include "text_area.h"

namespace afterhours {
namespace text_input {

/// A text field whose shape is config: one row, or several when
/// `with_multiline()` says so.
///
/// This is the composer that grows. The state is one component either way
/// (see state.h), but an imm entity's identity is its call site, so
///
/// ```cpp
/// if (grown) text_area(ctx, mk(parent), draft, config);
/// else       text_input(ctx, mk(parent), draft, config);
/// ```
///
/// is two fields with two drafts' worth of caret, selection and undo,
/// however unified the state underneath is. One call site is one field:
///
/// ```cpp
/// text_field(ctx, mk(parent), draft,
///            ComponentConfig{}
///                .with_size(ComponentSize{percent(1.f), pixels(36)})
///                .with_multiline(grown)
///                .with_auto_grow()
///                .with_max_lines(5)
///                .with_submit_on_enter());
/// ```
///
/// Text, caret, selection, undo, focus and the submit listener survive the
/// flip in both directions, line breaks included. What changes is what the
/// shape means: the length cap (256 codepoints one row, unlimited several, unless
/// the caller set their own), what paste does with a break, and who Escape
/// belongs to. Sizes are the caller's, as they are for both widgets --
/// with_auto_grow() only means anything multiline, and a label on the config
/// is text_input's row label, which a text area does not draw.
ElementResult text_field(HasUIContext auto &ctx, EntityParent ep_pair,
                         std::string &text,
                         ComponentConfig config = ComponentConfig()) {
  return config.text_multiline ? text_area(ctx, ep_pair, text, config)
                               : text_input(ctx, ep_pair, text, config);
}

} // namespace text_input

namespace ui {
namespace imm {
using afterhours::text_input::text_field;
} // namespace imm
} // namespace ui

} // namespace afterhours
