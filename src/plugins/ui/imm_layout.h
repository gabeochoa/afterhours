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

namespace afterhours {

namespace ui {

namespace imm {

/// Horizontal stack — a div with FlexDirection::Row preset.
///
/// Default size: percent(1.0) x children() — fills parent width, shrinks
/// to content height. Override with .with_size() if you need different
/// dimensions.
///
/// Usage:
/// ```cpp
/// // Fills parent width, height wraps content
/// auto row = hstack(ctx, mk(parent));
/// button(ctx, mk(row.ent()), ComponentConfig{}.with_label("A"));
/// button(ctx, mk(row.ent()), ComponentConfig{}.with_label("B"));
///
/// // Fixed height override
/// auto toolbar = hstack(ctx, mk(parent),
///     ComponentConfig{}.with_size(ComponentSize{percent(1.0f), pixels(48)}));
/// ```
ElementResult hstack(UIContextCore &ctx, EntityParent ep_pair,
                     ComponentConfig config = ComponentConfig());

ElementResult hstack(HasUIContext auto &ctx, EntityParent ep_pair,
                     ComponentConfig config = ComponentConfig()) {
  return hstack(ctx.core(), ep_pair, std::move(config));
}

/// Vertical stack — a div with FlexDirection::Column preset.
///
/// Default size: percent(1.0) x children() — fills parent width, shrinks
/// to content height. Override with .with_size() if you need different
/// dimensions.
///
/// Usage:
/// ```cpp
/// // Fills parent width, height wraps content
/// auto col = vstack(ctx, mk(parent));
/// button(ctx, mk(col.ent()), ComponentConfig{}.with_label("Top"));
/// button(ctx, mk(col.ent()), ComponentConfig{}.with_label("Bottom"));
///
/// // Fixed height override
/// auto sidebar = vstack(ctx, mk(parent),
///     ComponentConfig{}.with_size(ComponentSize{pixels(200), percent(1.0f)}));
/// ```
ElementResult vstack(UIContextCore &ctx, EntityParent ep_pair,
                     ComponentConfig config = ComponentConfig());

ElementResult vstack(HasUIContext auto &ctx, EntityParent ep_pair,
                     ComponentConfig config = ComponentConfig()) {
  return vstack(ctx.core(), ep_pair, std::move(config));
}

namespace detail {
/// Shared body for vsplit/hsplit.
template <size_t N>
std::array<ElementResult, N>
split_impl(UIContextCore &ctx, EntityParent ep_pair, FlexDirection dir,
           const Size (&sizes)[N], ComponentConfig config) {
  config.with_flex_direction(dir);
  // Fills its parent by default, unlike vstack/hstack which shrink-wrap.
  if (config.size.is_default)
    config.with_size(ComponentSize{percent(1.f), percent(1.f)});
  auto container = div(ctx, ep_pair, config);

  // Built in place: ElementResult holds a reference, so it is not
  // default-constructible. Braced-list expansion is left-to-right, which keeps
  // the regions in declared order.
  return [&]<size_t... I>(std::index_sequence<I...>) {
    return std::array<ElementResult, N>{
        div(ctx, mk(container.ent(), I),
            ComponentConfig{}.with_size(
                dir == FlexDirection::Column
                    ? ComponentSize{percent(1.f), sizes[I]}
                    : ComponentSize{sizes[I], percent(1.f)}))...};
  }(std::make_index_sequence<N>{});
}

template <size_t N>
std::array<ElementResult, N>
split_impl(HasUIContext auto &ctx, EntityParent ep_pair, FlexDirection dir,
           const Size (&sizes)[N], ComponentConfig config) {
  return split_impl(ctx.core(), ep_pair, dir, sizes, std::move(config));
}
} // namespace detail

/// Divide the parent into N stacked regions, returned all at once. N is
/// deduced from the size list. Sizes drive height; regions span the width.
///
/// ```cpp
/// auto [title, main, status] = vsplit(ctx, mk(entity),
///                                     {pixels(30), expand(1), pixels(30)});
/// ```
template <size_t N>
std::array<ElementResult, N> vsplit(UIContextCore &ctx, EntityParent ep_pair,
                                    const Size (&sizes)[N],
                                    ComponentConfig config = ComponentConfig()) {
  return detail::split_impl(ctx, ep_pair, FlexDirection::Column, sizes,
                            std::move(config));
}

template <size_t N>
std::array<ElementResult, N>
vsplit(HasUIContext auto &ctx, EntityParent ep_pair, const Size (&sizes)[N],
       ComponentConfig config = ComponentConfig()) {
  return vsplit(ctx.core(), ep_pair, sizes, std::move(config));
}

/// vsplit's row-major counterpart: sizes drive width, regions span the height.
///
/// ```cpp
/// auto [sidebar, content] = hsplit(ctx, mk(entity), {pixels(200), expand(1)});
/// ```
template <size_t N>
std::array<ElementResult, N> hsplit(UIContextCore &ctx, EntityParent ep_pair,
                                    const Size (&sizes)[N],
                                    ComponentConfig config = ComponentConfig()) {
  return detail::split_impl(ctx, ep_pair, FlexDirection::Row, sizes,
                            std::move(config));
}

template <size_t N>
std::array<ElementResult, N>
hsplit(HasUIContext auto &ctx, EntityParent ep_pair, const Size (&sizes)[N],
       ComponentConfig config = ComponentConfig()) {
  return hsplit(ctx.core(), ep_pair, sizes, std::move(config));
}


/// A draggable separator bar. `axis` is the direction it MOVES in: Axis::X for
/// a vertical bar between a left and right pane, Axis::Y for a horizontal one
/// between a top and bottom. Sizes itself thin across that axis and full-length
/// along the other, and sets the matching resize cursor.
///
/// Truthy on the frames it moved; `.as<float>()` is that frame's movement in
/// the same space as rect(). Delta, not position, so grabbing the bar off
/// centre does not jump it.
///
/// ```cpp
/// if (auto d = divider(ctx, mk(row.ent(), 1), Axis::X))
///   sidebar_width = std::clamp(sidebar_width + d.as<float>(), 120.f, 400.f);
/// ```
ElementResult divider(UIContextCore &ctx, EntityParent ep_pair, Axis axis,
                      ComponentConfig config = ComponentConfig());

ElementResult divider(HasUIContext auto &ctx, EntityParent ep_pair, Axis axis,
                      ComponentConfig config = ComponentConfig()) {
  return divider(ctx.core(), ep_pair, axis, std::move(config));
}


/// A static rule, the non-draggable sibling of divider(): `axis` is the
/// direction the line runs, so Axis::X is a horizontal rule (full width,
/// 1px tall) and Axis::Y a vertical one. Colour is the theme's subtle
/// border unless the config sets one.
ElementResult divider_line(UIContextCore &ctx, EntityParent ep_pair, Axis axis,
                           ComponentConfig config = ComponentConfig());

ElementResult divider_line(HasUIContext auto &ctx, EntityParent ep_pair,
                           Axis axis,
                           ComponentConfig config = ComponentConfig()) {
  return divider_line(ctx.core(), ep_pair, axis, std::move(config));
}


/// A small rounded readout chip, the value shown next to a slider or
/// stepper. Sizes to its text with 12px of horizontal padding; 28px tall.
/// Text is centred unless the caller picks an alignment.
ElementResult value_pill(UIContextCore &ctx, EntityParent ep_pair,
                         const std::string &text,
                         ComponentConfig config = ComponentConfig());

ElementResult value_pill(HasUIContext auto &ctx, EntityParent ep_pair,
                         const std::string &text,
                         ComponentConfig config = ComponentConfig()) {
  return value_pill(ctx.core(), ep_pair, text, std::move(config));
}


/// A compact settings column: rows added with settings_row() stack with
/// no gap; each row carries its own divider.
ElementResult settings_list(UIContextCore &ctx, EntityParent ep_pair,
                            ComponentConfig config = ComponentConfig());

ElementResult settings_list(HasUIContext auto &ctx, EntityParent ep_pair,
                            ComponentConfig config = ComponentConfig()) {
  return settings_list(ctx.core(), ep_pair, std::move(config));
}

/// One settings row: the label on the left, and the returned element is
/// the right-aligned value area the caller parents its control into. A
/// divider_line sits under the row.
ElementResult settings_row(UIContextCore &ctx, EntityParent ep_pair,
                           const std::string &label,
                           ComponentConfig config = ComponentConfig());

ElementResult settings_row(HasUIContext auto &ctx, EntityParent ep_pair,
                           const std::string &label,
                           ComponentConfig config = ComponentConfig()) {
  return settings_row(ctx.core(), ep_pair, label, std::move(config));
}


namespace detail {
/// Shared body for hsplit_pane/vsplit_pane.
std::array<ElementResult, 3> split_pane_impl(UIContextCore &ctx,
                                             EntityParent ep_pair,
                                             FlexDirection dir, float &ratio,
                                             ComponentConfig config,
                                             float min_ratio, float max_ratio);

std::array<ElementResult, 3> split_pane_impl(HasUIContext auto &ctx,
                                             EntityParent ep_pair,
                                             FlexDirection dir, float &ratio,
                                             ComponentConfig config,
                                             float min_ratio, float max_ratio) {
  return split_pane_impl(ctx.core(), ep_pair, dir, ratio, std::move(config),
                         min_ratio, max_ratio);
}
} // namespace detail

/// hsplit's two-region form with a draggable divider between them. `ratio` is
/// the left region's share of the container width and is updated in place as
/// the divider moves; the right region takes whatever is left.
///
/// Returns {left, divider, right}. The divider comes back so it can be styled
/// or resized like any other element -- it is deliberately not a config knob.
/// Clamped only to [0, 1]: a pane with a minimum width should clamp `ratio`
/// itself before the next call.
///
/// ```cpp
/// auto [nav, bar, body] = hsplit_pane(ctx, mk(root), state.nav_ratio);
/// bar.restyle(ctx, ComponentConfig{}.with_custom_background(theme::BORDER));
/// ```
std::array<ElementResult, 3>
hsplit_pane(UIContextCore &ctx, EntityParent ep_pair, float &ratio,
            ComponentConfig config = ComponentConfig(), float min_ratio = 0.f,
            float max_ratio = 1.f);

std::array<ElementResult, 3>
hsplit_pane(HasUIContext auto &ctx, EntityParent ep_pair, float &ratio,
            ComponentConfig config = ComponentConfig(), float min_ratio = 0.f,
            float max_ratio = 1.f) {
  return hsplit_pane(ctx.core(), ep_pair, ratio, std::move(config), min_ratio,
                     max_ratio);
}

/// vsplit's stacked counterpart: `ratio` is the top region's share of the
/// container height. Returns {top, divider, bottom}.
std::array<ElementResult, 3>
vsplit_pane(UIContextCore &ctx, EntityParent ep_pair, float &ratio,
            ComponentConfig config = ComponentConfig(), float min_ratio = 0.f,
            float max_ratio = 1.f);

std::array<ElementResult, 3>
vsplit_pane(HasUIContext auto &ctx, EntityParent ep_pair, float &ratio,
            ComponentConfig config = ComponentConfig(), float min_ratio = 0.f,
            float max_ratio = 1.f) {
  return vsplit_pane(ctx.core(), ep_pair, ratio, std::move(config), min_ratio,
                     max_ratio);
}


/// Invisible flexible spacer — expands to fill remaining space in a flex
/// container.  Useful for pushing siblings apart (e.g. a label on the left
/// and a control flush-right).
///
/// Default size: expand() x expand() — grows along the parent's flex axis.
/// Override with .with_size() for fixed or proportional spacers.
///
/// Usage:
/// ```cpp
/// auto row = hstack(ctx, mk(parent));
/// button(ctx, mk(row.ent()), ComponentConfig{}.with_label("Left"));
/// spacer(ctx, mk(row.ent()));            // pushes "Right" to the far edge
/// button(ctx, mk(row.ent()), ComponentConfig{}.with_label("Right"));
///
/// // Fixed-width gap
/// spacer(ctx, mk(row.ent()),
///     ComponentConfig{}.with_size(ComponentSize{pixels(16), pixels(1)}));
/// ```
ElementResult spacer(UIContextCore &ctx, EntityParent ep_pair,
                     ComponentConfig config = ComponentConfig());

ElementResult spacer(HasUIContext auto &ctx, EntityParent ep_pair,
                     ComponentConfig config = ComponentConfig()) {
  return spacer(ctx.core(), ep_pair, std::move(config));
}


/// A tray is a container that acts as a single tab stop.
/// Arrow keys move a selection highlight among its focusable children;
/// Enter/WidgetPress activates the selected child.
///
/// Usage:
/// ```cpp
/// auto t = tray(ctx, mk(parent),
///     ComponentConfig{}.with_size(ComponentSize{percent(1.0f), children()}));
/// button(ctx, mk(t.ent()), ComponentConfig{}.with_label("A"));
/// button(ctx, mk(t.ent()), ComponentConfig{}.with_label("B"));
/// button(ctx, mk(t.ent()), ComponentConfig{}.with_label("C"));
/// ```
ElementResult tray(UIContextCore &ctx, EntityParent ep_pair,
                   ComponentConfig config = ComponentConfig());

ElementResult tray(HasUIContext auto &ctx, EntityParent ep_pair,
                   ComponentConfig config = ComponentConfig()) {
  return tray(ctx.core(), ep_pair, std::move(config));
}

enum struct AlertLevel { Info, Success, Warning, Error };

inline Color alert_level_color(const Theme &theme, AlertLevel level) {
  switch (level) {
  case AlertLevel::Info: return theme.accent;
  case AlertLevel::Success: return theme.success;
  case AlertLevel::Warning: return theme.warning;
  case AlertLevel::Error: return theme.error;
  }
  return theme.accent;
}

inline std::string_view alert_level_name(AlertLevel level) {
  switch (level) {
  case AlertLevel::Info: return "info";
  case AlertLevel::Success: return "success";
  case AlertLevel::Warning: return "warning";
  case AlertLevel::Error: return "error";
  }
  return "info";
}

inline std::string_view alert_level_glyph(AlertLevel level) {
  switch (level) {
  case AlertLevel::Info: return "i";
  case AlertLevel::Success: return "v";
  case AlertLevel::Warning: return "!";
  case AlertLevel::Error: return "x";
  }
  return "i";
}

/// Inline alert/callout: a persistent, full-width row distinct from the
/// transient toast plugin. Caller owns visibility; returns true only on the
/// frame the close button is clicked. A non-empty config.label is the title
/// and message is the body; otherwise message is the sole text.
ElementResult alert(UIContextCore &ctx, EntityParent ep_pair,
                    std::string_view message, ComponentConfig config = {},
                    AlertLevel level = AlertLevel::Info,
                    bool dismissible = true);

ElementResult alert(HasUIContext auto &ctx, EntityParent ep_pair,
                    std::string_view message, ComponentConfig config = {},
                    AlertLevel level = AlertLevel::Info,
                    bool dismissible = true) {
  return alert(ctx.core(), ep_pair, message, std::move(config), level,
               dismissible);
}


/// Orientation for separator widgets
enum struct SeparatorOrientation {
  Horizontal, // Thin horizontal line (default)
  Vertical,   // Thin vertical line
};

/// Creates a visual separator line between UI sections.
///
/// @param ctx The UI context
/// @param ep_pair Entity-parent pair for hierarchy
/// @param orientation Horizontal (thin height) or Vertical (thin width)
/// @param config Component configuration
///
/// Features:
/// - Horizontal line by default (fills parent width, thin height)
/// - Vertical orientation available
/// - Uses Theme::Usage::Secondary by default for subtle appearance
/// - Optional label creates "--- Label ---" style separator
///
/// Usage:
/// ```cpp
/// // Simple horizontal separator
/// separator(ctx, mk(parent));
///
/// // Vertical separator
/// separator(ctx, mk(parent), SeparatorOrientation::Vertical);
///
/// // Labeled separator (section divider)
/// separator(ctx, mk(parent), SeparatorOrientation::Horizontal,
///           ComponentConfig{}.with_label("Settings"));
/// ```
ElementResult
separator(UIContextCore &ctx, EntityParent ep_pair,
          SeparatorOrientation orientation = SeparatorOrientation::Horizontal,
          ComponentConfig config = ComponentConfig());

ElementResult
separator(HasUIContext auto &ctx, EntityParent ep_pair,
          SeparatorOrientation orientation = SeparatorOrientation::Horizontal,
          ComponentConfig config = ComponentConfig()) {
  return separator(ctx.core(), ep_pair, orientation, std::move(config));
}


ElementResult
icon_row(UIContextCore &ctx, EntityParent ep_pair,
         afterhours::texture_manager::Texture spritesheet,
         detail::ItemList<afterhours::texture_manager::Rectangle> frames,
         float scale = 1.f, ComponentConfig config = ComponentConfig());

template <typename Container>
ElementResult icon_row(HasUIContext auto &ctx, EntityParent ep_pair,
                       afterhours::texture_manager::Texture spritesheet,
                       const Container &frames, float scale = 1.f,
                       ComponentConfig config = ComponentConfig()) {
  return icon_row(
      ctx.core(), ep_pair, spritesheet,
      detail::item_list<afterhours::texture_manager::Rectangle>(frames),
      scale, std::move(config));
}


} // namespace imm

} // namespace ui

} // namespace afterhours

#ifndef AH_COMPILED
#include "imm_layout_impl.h"
#endif
