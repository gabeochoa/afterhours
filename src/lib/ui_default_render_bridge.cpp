// Bridge alone: runtime bool references both renderers.

#include "../plugins/ui/component_init.h"
#include "../plugins/ui/rendering.h"
#include "../plugins/ui/tooltip.h"
#include "../plugins/ui/utilities.h"

namespace afterhours {
namespace ui {

template struct UIPluginRenderBridge<DefaultAction>;
template void register_render_systems<DefaultAction>(SystemManager &,
                                                      DefaultAction);
template void register_batched_render_systems<DefaultAction>(SystemManager &,
                                                              DefaultAction);

} // namespace ui
} // namespace afterhours
