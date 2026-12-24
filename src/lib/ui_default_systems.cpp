// Explicit instantiation: every member compiles every backend.

#include "../plugins/ui/component_init.h"
#include "../plugins/ui/rendering.h"
#include "../plugins/ui/tooltip.h"

namespace afterhours {
namespace ui {

template struct BeginUIContextManager<DefaultAction>;
template struct PublishContextTheme<DefaultAction>;
template struct TrackIfComponentWillBeRendered<DefaultAction>;
template struct EndUIContextManager<DefaultAction>;
template struct ComputeVisualFocusId<DefaultAction>;
template struct RevealKeyboardFocus<DefaultAction>;
template struct ResolveHitTarget<DefaultAction>;
template struct HandleClicks<DefaultAction>;
template struct InputExclusivitySystem<DefaultAction>;
template struct CloseDropdownOnClickOutside<DefaultAction>;
template struct HandleTabbing<DefaultAction>;
template struct DispatchShortcuts<DefaultAction>;
template struct HandleTrayNavigation<DefaultAction>;
template struct HandleDrags<DefaultAction>;
template struct HandleSelectableText<DefaultAction>;
template struct HandleLeftRight<DefaultAction>;
template struct HandleSelectOnFocus<DefaultAction>;
template struct UpdateDropdownOptions<DefaultAction>;
template struct HandleDragGroupsPreLayout<DefaultAction>;
template struct HandleDragGroupsPostLayout<DefaultAction>;
template struct HandleScrollbarDrag<DefaultAction>;
template struct HandleScrollInput<DefaultAction>;
template struct UpdateTooltips<DefaultAction>;

} // namespace ui
} // namespace afterhours
