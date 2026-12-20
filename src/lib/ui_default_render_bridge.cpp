// The DefaultAction render bridge and the two registrations that reach
// it, alone in a unit because of what the bridge still is: it picks its
// renderer with a runtime bool, so an app that registers through it
// references both renderers, exactly as it did header-only. Putting a
// registration in a renderer's own unit would spread that to apps that
// construct one renderer directly, which today link only that one.
//
// A bridge that takes the renderer as a template argument deletes this
// unit and replaces it with two, one variant and its registration each.
// ui_default_render.cpp and the two renderer units do not change then,
// which is the reason they are split this way now rather than after.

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
