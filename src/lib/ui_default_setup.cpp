// No renderer here; setup/run carry caller's pack.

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
