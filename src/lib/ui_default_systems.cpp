// The UI update systems for DefaultAction, instantiated once. UI group,
// because nothing below the UI runs them, and a bridge rather than the
// compiled UI: a custom action enum still instantiates its own from the
// headers, and a system leaves this list when its body moves behind the
// UI context core and an action port. See docs/compiled_mode.md.
//
// Explicit instantiation takes every member, used or not, which is the
// point and also the cost: a member nobody called has to compile for
// DefaultAction on every backend now, not only in the game that calls it.
// rendering.h rather than systems.h for that reason: the selectable text
// system resolves a text inset through a helper rendering.h defines, so
// its body only ever compiled in a unit that had included both.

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
