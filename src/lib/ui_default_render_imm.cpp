// The immediate DefaultAction renderer, alone in a unit so the batched
// renderer is not linked by an app that never named it. See
// ui_default_render_bridge.cpp for what registering through the bridge
// still costs today.

#include "../plugins/ui/component_init.h"
#include "../plugins/ui/rendering.h"

namespace afterhours {
namespace ui {

template struct RenderImm<DefaultAction>;

} // namespace ui
} // namespace afterhours
