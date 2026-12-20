// The batched DefaultAction renderer, alone in a unit so the immediate
// renderer is not linked by an app that never named it. The command
// buffer and the batched renderer under it are not templates and come
// with the system that constructs them. See
// ui_default_render_bridge.cpp for what registering through the bridge
// still costs today.

#include "../plugins/ui/component_init.h"
#include "../plugins/ui/rendering.h"

namespace afterhours {
namespace ui {

template struct RenderBatched<DefaultAction>;

} // namespace ui
} // namespace afterhours
