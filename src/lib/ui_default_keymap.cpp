// Alone: custom-enum games call keymap, mustn't link bridges.

#include "../plugins/ui/component_init.h"
#include "../plugins/ui/rendering.h"
#include "../plugins/ui/tooltip.h"
#include "../plugins/ui/utilities.h"

namespace afterhours {
namespace ui {

template input::ProvidesInputMapping::GameMapping
default_keymap<DefaultAction>();

} // namespace ui
} // namespace afterhours
