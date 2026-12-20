// DefaultAction setup: the root and its singletons, and the
// update bridges a frame is registered through. The non-template systems
// the bridges construct (autolayout, the entity mapping, scroll sync)
// come with them, because the unit that constructs a system is the unit
// that emits it.
//
// component_init.h, rendering.h and tooltip.h are here for the names
// the templates in utilities.h mention, in the order ui.h gives them.
// No renderer is instantiated here, so a headless program that only sets
// the UI up links none. setup and run themselves are not here: the
// caller's system pack is part of their type. See utilities.h.

#include "../plugins/ui/component_init.h"
#include "../plugins/ui/rendering.h"
#include "../plugins/ui/tooltip.h"
#include "../plugins/ui/utilities.h"

namespace afterhours {
namespace ui {

template Entity &init_ui_plugin<DefaultAction>();
template std::vector<std::unique_ptr<SystemBase>>
make_layout_systems<DefaultAction>();
template std::vector<std::unique_ptr<SystemBase>>
make_post_layout_systems<DefaultAction>();
template struct UIPluginPreUpdateBridge<DefaultAction>;
template struct UIPluginLayoutBridge<DefaultAction>;
template struct UIPluginPostLayoutBridge<DefaultAction>;
template struct UIPluginPostUpdateBridge<DefaultAction>;
template void enforce_singletons<DefaultAction>(SystemManager &);
template void register_before_ui_updates<DefaultAction>(SystemManager &);
template void register_layout_systems<DefaultAction>(SystemManager &);
template void register_post_layout_systems<DefaultAction>(SystemManager &);
template void register_after_ui_updates<DefaultAction>(SystemManager &);

} // namespace ui
} // namespace afterhours
