#pragma once

#include "state.h"

namespace afterhours {
namespace text_input {

// Same type; hand-built states start single-line (set_multiline(true)).
template <TextStorage Storage = StringStorage>
using HasTextAreaStateT = HasTextInputStateT<Storage>;

using HasTextAreaState = HasTextAreaStateT<StringStorage>;

} // namespace text_input
} // namespace afterhours
