// The DefaultAction keymap, alone in a unit because it is the one part
// of the set a game with its own action enum also calls: text editing
// reads the platform chords through default_keymap<DefaultAction>
// whatever enum the app fused its own actions into. In the setup unit
// that call would link every DefaultAction bridge and system into a game
// that instantiates its own.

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
