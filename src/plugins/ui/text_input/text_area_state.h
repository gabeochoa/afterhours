#pragma once

#include "state.h"

namespace afterhours {
namespace text_input {

// There is one text field state now (see state.h), so these are the same type
// rather than a base and a derived component an entity could only have one
// of. The spellings stay because callers, tests and docs use them, and a
// field reached through either name is the field.
//
// A state built by hand through this name starts single-line, with the
// single-line length cap: say set_multiline(true) if nothing is going to
// draw it with text_area, which does that itself every frame.
template <TextStorage Storage = StringStorage>
using HasTextAreaStateT = HasTextInputStateT<Storage>;

using HasTextAreaState = HasTextAreaStateT<StringStorage>;

} // namespace text_input
} // namespace afterhours
