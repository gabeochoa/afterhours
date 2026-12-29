#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

#include "../../polyline.h"
#include "component_init.h"
#include "element_result.h"
#include "entity_management.h"
#include "imm_components.h"

namespace afterhours {

namespace ui {

namespace imm {

enum struct DockEdge { Left, Right, Top, Bottom };

/// What the caller keeps between frames, and probably in a settings file.
/// `size` is the panel's preferred width or height in pixels() units; a
/// container too small for it shows less without forgetting the preference,
/// and collapsing doesn't touch it at all.
struct DockPanelState {
  float size = 240.f;
  bool collapsed = false;
};

struct DockPanelConfig {
  DockEdge edge = DockEdge::Left;
  std::string title;
  float min_size = 120.f;
  // Zero means no cap beyond what the container can spare.
  float max_size = 0.f;
  // Room the drag has to leave the main content. Zero lets a panel take
  // everything the divider doesn't.
  float min_content_size = 0.f;
  float collapsed_size = 32.f;
  float header_height = 36.f;
  float divider_thickness = 4.f;
  bool collapsible = true;
  bool resizable = true;
  // Unset means the theme's surface. The container's own background stays
  // the container's, so styling the editor doesn't repaint its panels.
  std::optional<Color> panel_color;
};

struct DockPanelResult {
  ElementResult element;
  bool toggled = false;
  bool resized = false;
  bool collapsed = false;
  // What the panel actually got this frame, which a small container can
  // make less than the state asked for.
  float size = 0.f;

  operator bool() const { return toggled || resized; }
  Entity &ent() const { return element.ent(); }
};

/// A panel docked to one edge of its container, with the rest of the room
/// going to the main content.
///
/// ```cpp
/// dock_panel(ctx, mk(root), state.outline,
///            DockPanelConfig{.edge = DockEdge::Left, .title = "Outline"},
///            [&](Entity &body) { /* outline rows */ },
///            [&](Entity &content) { /* the document */ });
/// ```
///
/// This is the small helper over `divider()` that apps kept re-deriving:
/// which way a drag grows the panel on each edge, where the minima stop it,
/// and what collapse does to the layout. It isn't a workspace -- panels
/// don't move between edges, tab together, or float, and nesting calls is
/// how you get a left panel with a bottom one inside the remaining room.
///
/// The panel clips its body, because a panel dragged narrow shouldn't paint
/// rows over the document. The main content doesn't clip: it usually owns
/// its own scrolling, and overlays hung off it would be the first casualty.
/// A collapsed panel doesn't run its body callback at all and leaves no
/// divider behind, only a strip with the way back in it. The config's debug
/// name prefixes every part, which is how nested docks stay tellable apart
/// in a layout dump.
template <typename PanelBody, typename MainBody>
DockPanelResult dock_panel(HasUIContext auto &ctx, EntityParent ep_pair,
                           DockPanelState &state,
                           const DockPanelConfig &dock,
                           PanelBody &&panel_body, MainBody &&main_body,
                           ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);
  const bool vertical =
      dock.edge == DockEdge::Left || dock.edge == DockEdge::Right;
  const bool panel_first =
      dock.edge == DockEdge::Left || dock.edge == DockEdge::Top;
  const ScalingMode mode =
      config.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode);
  const float scale =
      mode == ScalingMode::Adaptive && ctx.theme.ui_scale > 0.f
          ? ctx.theme.ui_scale
          : 1.f;
  const std::string prefix =
      config.debug_name.empty() ? config.part_name("dock_panel")
                                : config.debug_name;

  // Last frame's box, read before init overwrites anything. The drag clamp
  // needs the container's extent and layout hasn't run yet; split_pane lives
  // with the same lag, and a first frame simply has no container cap.
  float extent = 0.f;
  if (entity.template has<UIComponent>()) {
    const Rectangle box = entity.template get<UIComponent>().rect();
    extent = (vertical ? box.width : box.height) / scale;
  }

  if (config.size.is_default)
    config.with_size(ComponentSize{percent(1.f), percent(1.f)});
  config.with_flex_direction(vertical ? FlexDirection::Row
                                       : FlexDirection::Column)
      .with_debug_name(prefix);
  init_component(ctx, ep_pair, config, ComponentType::Div, false,
                 "dock_panel");

  // Reserving pairs doesn't touch layout order, so the panel, header and
  // toggle can be known before anything builds. That matters on the right
  // and bottom edges, where the content goes first: a collapse press read
  // only when the panel finally builds would leave a divider standing for
  // a frame.
  auto panel_pair = mk(entity, 0);
  auto divider_pair = mk(entity, 1);
  auto content_pair = mk(entity, 2);
  auto [panel_entity, panel_parent] = deref(panel_pair);
  auto header_pair = mk(panel_entity, 0);
  auto [header_entity, header_parent] = deref(header_pair);
  auto toggle_pair = mk(header_entity, 1);
  auto [toggle_entity, toggle_parent] = deref(toggle_pair);

  bool toggled = false;
  if (dock.collapsible && !config.disabled &&
      toggle_entity.template has<HasClickListener>() &&
      toggle_entity.template get<HasClickListener>().down) {
    // Consumed here so the button below, which reads the same flag, can't
    // flip it back.
    toggle_entity.template get<HasClickListener>().down = false;
    state.collapsed = !state.collapsed;
    toggled = true;
  }
  const bool collapsed = dock.collapsible && state.collapsed;

  const float min_size = std::max(0.f, dock.min_size);
  float cap = dock.max_size > 0.f ? dock.max_size : 1e9f;
  state.size = std::clamp(state.size, min_size, std::max(min_size, cap));
  if (extent > 0.f)
    cap = std::min(cap, extent - dock.divider_thickness -
                            std::max(0.f, dock.min_content_size));
  cap = std::max(min_size, cap);
  float shown = collapsed ? std::max(0.f, dock.collapsed_size)
                          : std::min(state.size, cap);

  Entity *panel_built = nullptr;
  const auto panel_size = [&](float size) {
    return vertical ? ComponentSize{pixels(size), percent(1.f)}
                    : ComponentSize{percent(1.f), pixels(size)};
  };

  auto build_panel = [&] {
    auto panel =
        div(ctx, panel_pair,
            ComponentConfig::inherit_from(config, prefix + "_panel")
                .without_border()
                .disable_rounded_corners()
                .with_size(panel_size(shown))
                .with_scaling_mode(mode)
                .with_flex_direction(FlexDirection::Column)
                .with_overflow(Overflow::Hidden)
                .with_custom_background(
                    dock.panel_color.value_or(ctx.theme.surface))
                .with_debug_name(prefix + "_panel"));
    panel_built = &panel.ent();

    if (!dock.title.empty() || dock.collapsible) {
      const float header_h =
          collapsed && !vertical ? shown : dock.header_height;
      auto header = div(
          ctx, header_pair,
          ComponentConfig::inherit_from(config, prefix + "_header")
              .without_border()
              .disable_rounded_corners()
              .with_size(ComponentSize{percent(1.f), pixels(header_h)})
              .with_scaling_mode(mode)
              .with_flex_direction(FlexDirection::Row)
              .with_align_items(AlignItems::Center)
              .with_transparent_bg()
              .with_debug_name(prefix + "_header"));
      // A vertical strip has no room for a title it wouldn't clip to a
      // letter or two; a horizontal one keeps it.
      if (!dock.title.empty() && (!collapsed || !vertical))
        div(ctx, mk(header.ent(), 0),
            ComponentConfig::inherit_from(config, prefix + "_title")
                .without_border()
                .disable_rounded_corners()
                .with_size(ComponentSize{expand(), percent(1.f)})
                .with_scaling_mode(mode)
                .with_transparent_bg()
                .with_label(dock.title)
                .with_alignment(TextAlignment::Left)
                .with_text_inset(12.f, 0.f)
                .with_ignore_pointer_events()
                .with_skip_tabbing(true)
                .with_debug_name(prefix + "_title"));
      if (dock.collapsible) {
        // Toward the edge to put the panel away, away from it to bring it
        // back.
        const auto toward = dock.edge == DockEdge::Left
                                ? polyline::ChevronDirection::Left
                            : dock.edge == DockEdge::Right
                                ? polyline::ChevronDirection::Right
                            : dock.edge == DockEdge::Top
                                ? polyline::ChevronDirection::Up
                                : polyline::ChevronDirection::Down;
        const auto away = dock.edge == DockEdge::Left
                              ? polyline::ChevronDirection::Right
                          : dock.edge == DockEdge::Right
                              ? polyline::ChevronDirection::Left
                          : dock.edge == DockEdge::Top
                              ? polyline::ChevronDirection::Down
                              : polyline::ChevronDirection::Up;
        const auto direction = collapsed ? away : toward;
        const Color chevron = config.custom_text_color.value_or(ctx.theme.font);
        button(
            ctx, toggle_pair,
            ComponentConfig::inherit_from(config, prefix + "_toggle")
                .without_border()
                .disable_rounded_corners()
                .with_size(ComponentSize{pixels(32.f), percent(1.f)})
                .with_scaling_mode(mode)
                .with_transparent_bg()
                .with_label("")
                .with_accessible(AccessibleRole::Button,
                                 fmt::format("{} {}", collapsed ? "Expand"
                                                                : "Collapse",
                                             dock.title.empty() ? "panel"
                                                                : dock.title))
                .with_debug_name(prefix + "_toggle")
                .with_on_draw_fg([direction, chevron](RectangleType r) {
                  const float size = std::min(r.width, r.height) * 0.42f;
                  polyline::draw_chevron_in_rect(
                      RectangleType{r.x + (r.width - size) / 2.f,
                                    r.y + (r.height - size) / 2.f, size, size},
                      direction, 2.f, chevron);
                }));
      }
    }

    if (!collapsed) {
      auto body =
          div(ctx, mk(panel.ent(), 1),
              ComponentConfig::inherit_from(config, prefix + "_body")
                  .without_border()
                  .disable_rounded_corners()
                  .with_size(ComponentSize{percent(1.f), expand()})
                  .with_scaling_mode(mode)
                  .with_flex_direction(FlexDirection::Column)
                  .with_overflow(Overflow::Hidden)
                  .with_transparent_bg()
                  .with_debug_name(prefix + "_body"));
      panel_body(body.ent());
    }
  };

  bool resized = false;
  auto build_divider = [&] {
    if (collapsed)
      return;
    auto bar_config = ComponentConfig{}
                          .with_size(vertical
                                         ? ComponentSize{pixels(dock.divider_thickness),
                                                         percent(1.f)}
                                         : ComponentSize{percent(1.f),
                                                         pixels(dock.divider_thickness)})
                          .with_scaling_mode(mode)
                          .with_custom_background(ctx.theme.subtle_border())
                          .disable_rounded_corners()
                          .with_debug_name(prefix + "_divider");
    if (!dock.resizable || config.disabled) {
      div(ctx, divider_pair, bar_config.with_skip_tabbing(true));
      return;
    }
    auto bar =
        divider(ctx, divider_pair, vertical ? Axis::X : Axis::Y, bar_config);
    if (!bar)
      return;
    // The divider reports screen pixels; the state lives in pixels() units.
    // A right or bottom panel grows as the bar moves the other way, which
    // is the sign every hand-rolled copy eventually gets backwards once.
    const float delta = bar.template as<float>() / scale;
    const float wanted =
        std::clamp(shown + (panel_first ? delta : -delta), min_size, cap);
    resized = wanted != shown;
    // The drag starts from what the panel actually got, so a container that
    // was squeezing it doesn't leave the first stretch of the drag dead.
    state.size = wanted;
    shown = wanted;
    if (panel_built) {
      // The panel built before the bar on the left and top edges; resize it
      // in place so the bar tracks the cursor this frame, not the next.
      UIComponent &cmp = panel_built->template get<UIComponent>();
      if (vertical)
        cmp.set_desired_width(pixels(shown));
      else
        cmp.set_desired_height(pixels(shown));
    }
  };

  auto build_content = [&] {
    auto content =
        div(ctx, content_pair,
            ComponentConfig::inherit_from(config, prefix + "_content")
                .without_border()
                .disable_rounded_corners()
                .with_size(ComponentSize{expand(), expand()})
                .with_scaling_mode(mode)
                .with_flex_direction(FlexDirection::Column)
                .with_transparent_bg()
                .with_debug_name(prefix + "_content"));
    main_body(content.ent());
  };

  if (panel_first) {
    build_panel();
    build_divider();
    build_content();
  } else {
    build_content();
    build_divider();
    build_panel();
  }

  return DockPanelResult{ElementResult{toggled || resized, entity}, toggled,
                         resized, collapsed, shown};
}

}

}

}
