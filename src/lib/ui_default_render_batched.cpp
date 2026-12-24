// Alone so immediate renderer isn't linked.

#include "../plugins/ui/component_init.h"
#include "../plugins/ui/rendering.h"

namespace afterhours {
namespace ui {

template struct RenderBatched<DefaultAction>;

} // namespace ui
} // namespace afterhours
