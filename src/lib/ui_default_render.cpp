// What both DefaultAction render registrations need, and neither
// renderer: the debug autolayout roots the bridge runs, and the tooltip
// drawn after it. An archive is pulled in by the object, so a common
// unit holding a renderer would link that renderer into every app, and
// a renderer unit holding a registration would link the bridge into an
// app that constructed the renderer itself.

#include "../plugins/ui/component_init.h"
#include "../plugins/ui/rendering.h"
#include "../plugins/ui/tooltip.h"

namespace afterhours {
namespace ui {

template struct RenderDebugAutoLayoutRoots<DefaultAction>;
template struct RenderTooltip<DefaultAction>;

} // namespace ui
} // namespace afterhours
