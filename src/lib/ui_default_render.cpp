// Common render needs, neither renderer (archive pulls objects).

#include "../plugins/ui/component_init.h"
#include "../plugins/ui/rendering.h"
#include "../plugins/ui/tooltip.h"

namespace afterhours {
namespace ui {

template struct RenderDebugAutoLayoutRoots<DefaultAction>;
template struct RenderTooltip<DefaultAction>;

} // namespace ui
} // namespace afterhours
