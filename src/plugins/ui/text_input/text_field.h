#pragma once

#include "component.h"
#include "text_area.h"

namespace afterhours {
namespace text_input {

// One call site: branching between widgets would make two imm entities.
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
