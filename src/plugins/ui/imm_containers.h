#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <fstream>
#include <string>
#include <utility>

#include "../../config.h"
#include "../../ecs.h"
#include "overlay.h"
#include "../input_system.h"
#include "component_init.h"
#include "components.h"
#include "element_result.h"
#include "measure_config.h"
#include "entity_management.h"
#include "fmt/format.h"
#include "rendering.h"
#include "rounded_corners.h"

#include "imm_primitives.h"
#include "imm_layout.h"
#include "imm_controls.h"

namespace afterhours {

namespace ui {

namespace imm {

ElementResult dropdown(UIContextCore &ctx, UIActionPort actions,
                       EntityParent ep_pair, detail::StringList options,
                       size_t &option_index,
                       ComponentConfig config = ComponentConfig());

template <typename Container>
ElementResult dropdown(HasUIContext auto &ctx, EntityParent ep_pair,
                       const Container &options, size_t &option_index,
                       ComponentConfig config = ComponentConfig()) {
  static_assert(
      ui::detail::has_ui_action<
          typename std::remove_reference_t<decltype(ctx)>::value_type>(
          UIAction::MenuBack),
      "dropdown needs a MenuBack action to close on");
  return dropdown(ctx.core(), ctx.action_port(), ep_pair,
                  detail::string_list(options), option_index,
                  std::move(config));
}


// TODO: Consider making navigation_bar a thin wrapper around
// stepper(num_visible=3)
ElementResult navigation_bar(UIContextCore &ctx, EntityParent ep_pair,
                             detail::StringList options, size_t &option_index,
                             ComponentConfig config = ComponentConfig());

template <typename Container>
ElementResult navigation_bar(HasUIContext auto &ctx, EntityParent ep_pair,
                             const Container &options, size_t &option_index,
                             ComponentConfig config = ComponentConfig()) {
  return navigation_bar(ctx.core(), ep_pair, detail::string_list(options),
                        option_index, std::move(config));
}


/// Tab container - horizontal row of tabs for organizing content into panels
///
/// @param ctx The UI context
/// @param ep_pair Entity-parent pair for hierarchy
/// @param tab_labels Container of tab label strings
/// @param active_tab Reference to the currently active tab index
/// @param config Component configuration
/// @param active_config Overrides applied to the active tab only, after the
///        built-in active-tab styling (see ComponentConfig::apply_overrides).
///        Empty (the default) leaves the active tab unchanged; for example,
///        pass a config with with_border_top() and top-rounded corners to
///        replace the bottom underline with a top edge.
///
/// Features:
/// - Horizontal row of equally-sized tabs
/// - Active tab highlighting (different background)
/// - Click to switch tabs
/// - Keyboard navigation (arrows when focused)
///
/// Usage:
/// ```cpp
/// size_t current_tab = 0;
/// std::array<std::string_view, 3> tabs = {"Tab one", "Tab two", "Tab three"};
///
/// if (auto result = tab_container(ctx, mk(parent), tabs, current_tab); result)
/// {
///   // Tab changed - play sound, log, etc.
/// }
///
/// // Render content based on current_tab (updated by tab_container)
/// render_tab_content[current_tab](ctx, parent, theme);
/// ```
ElementResult tab_container(UIContextCore &ctx, EntityParent ep_pair,
                            detail::StringList tab_labels, size_t &active_tab,
                            ComponentConfig config = ComponentConfig(),
                            ComponentConfig active_config = ComponentConfig());

template <typename Container>
ElementResult tab_container(HasUIContext auto &ctx, EntityParent ep_pair,
                            const Container &tab_labels, size_t &active_tab,
                            ComponentConfig config = ComponentConfig(),
                            ComponentConfig active_config = ComponentConfig()) {
  return tab_container(ctx.core(), ep_pair, detail::string_list(tab_labels),
                       active_tab, std::move(config), std::move(active_config));
}


/// Segmented control - iOS-style row of equal segments inside an outer
/// track, with the selected segment shown as a pill.
///
/// @param ctx The UI context
/// @param ep_pair Entity-parent pair for hierarchy
/// @param labels Container of segment label strings
/// @param selected_index Reference to the currently selected index (owned by
///        the caller, updated on change)
/// @param config Component configuration
///
/// Features:
/// - Equal-width segments (expand) inside a Secondary track
/// - Selected segment drawn as a Surface pill with Font text; inactive
///   segments are transparent with FontMuted text
/// - Click another segment to select it; clicking the selected segment is a
///   no-op (returns false)
/// - Stale selected index is clamped; empty labels are safe
///
/// Usage:
/// ```cpp
/// size_t selected = 0;
/// std::array<std::string_view, 3> options = {"Day", "Week", "Month"};
///
/// if (segmented_control(ctx, mk(parent), options, selected); selected == 1)
/// {
///   // Week selected
/// }
/// ```
ElementResult segmented_control(UIContextCore &ctx, EntityParent ep_pair,
                                detail::StringList labels,
                                size_t &selected_index,
                                ComponentConfig config = ComponentConfig());

template <typename Container>
ElementResult segmented_control(HasUIContext auto &ctx, EntityParent ep_pair,
                                const Container &labels, size_t &selected_index,
                                ComponentConfig config = ComponentConfig()) {
  return segmented_control(ctx.core(), ep_pair, detail::string_list(labels),
                           selected_index, std::move(config));
}


/// Frame style variants for decorative_frame()
enum struct DecorativeFrameStyle {
  KraftPaper, // Layered borders with corner accents (scrapbook feel)
  Simple,     // Single border with background
  Inset,      // Inset/sunken effect with shadow
};

/// Creates a decorative frame/border around content.
///
/// @param ctx The UI context
/// @param ep_pair Entity-parent pair for hierarchy
/// @param config Component configuration
/// @param style Frame style variant (default: KraftPaper)
///
/// Features:
/// - Multiple layered borders for depth
/// - Corner accent decorations
/// - Configurable colors via theme or custom
/// - Non-interactive (purely decorative)
///
/// Usage:
/// ```cpp
/// // Simple kraft-paper style frame using theme colors
/// auto frame = decorative_frame(ctx, mk(parent),
///     ComponentConfig{}
///         .with_size(pixels(400), pixels(300))
///         .with_background(Theme::Usage::Secondary));
///
/// // Custom colored frame
/// auto frame = decorative_frame(ctx, mk(parent),
///     ComponentConfig{}
///         .with_size(pixels(400), pixels(300))
///         .with_custom_background(kraft_tan)
///         .with_border(frame_brown, 12.0f));
/// ```
ElementResult
decorative_frame(UIContextCore &ctx, EntityParent ep_pair,
                 ComponentConfig config = ComponentConfig(),
                 DecorativeFrameStyle style = DecorativeFrameStyle::KraftPaper);

ElementResult decorative_frame(
    HasUIContext auto &ctx, EntityParent ep_pair,
    ComponentConfig config = ComponentConfig(),
    DecorativeFrameStyle style = DecorativeFrameStyle::KraftPaper) {
  return decorative_frame(ctx.core(), ep_pair, std::move(config), style);
}


} // namespace imm

} // namespace ui

} // namespace afterhours

#ifndef AH_COMPILED
#include "imm_containers_impl.h"
#endif
