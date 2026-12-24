#pragma once

#include <algorithm>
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

// Caller-owned; size is preferred, so a squeeze does not forget it.
struct DockPanelState {
  float size = 240.f;
  bool collapsed = false;
};

struct DockPanelConfig {
  DockEdge edge = DockEdge::Left;
  std::string title;
  float min_size = 120.f;
  float max_size = 0.f; // 0: only the container caps it
  float min_content_size = 0.f;
  float collapsed_size = 32.f;
  float header_height = 36.f;
  float divider_thickness = 4.f;
  bool collapsible = true;
  bool resizable = true;
  std::optional<Color> panel_color;
};

struct DockPanelResult {
  ElementResult element;
  bool toggled = false;
  bool resized = false;
  bool collapsed = false;
  float size = 0.f; // what the panel actually got

  operator bool() const { return toggled || resized; }
  Entity &ent() const { return element.ent(); }
};

// Dock a clipped panel to one edge; collapsed skips its body callback.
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
      config.debug_name.empty() ? "dock_panel" : config.debug_name;

  // Last frame's box: layout has not run, so a resize lags a frame.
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

  // Reserve pairs first, so a right/bottom toggle lands this frame.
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
    // Consume the press so the button below cannot flip it back.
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

  const auto part = [&](const char *suffix, ComponentSize size) {
    return ComponentConfig::inherit_from(config, prefix + suffix)
        .without_border()
        .disable_rounded_corners()
        .with_size(size)
        .with_scaling_mode(mode);
  };

  auto build_panel = [&] {
    auto panel =
        div(ctx, panel_pair,
            part("_panel", panel_size(shown))
                .with_flex_direction(FlexDirection::Column)
                .with_overflow(Overflow::Hidden)
                .with_custom_background(
                    dock.panel_color.value_or(ctx.theme.surface)));
    panel_built = &panel.ent();

    if (!dock.title.empty() || dock.collapsible) {
      const float header_h =
          collapsed && !vertical ? shown : dock.header_height;
      auto header = div(
          ctx, header_pair,
          part("_header", ComponentSize{percent(1.f), pixels(header_h)})
              .with_flex_direction(FlexDirection::Row)
              .with_align_items(AlignItems::Center)
              .with_transparent_bg());
      if (!dock.title.empty() && (!collapsed || !vertical))
        div(ctx, mk(header.ent(), 0),
            part("_title", ComponentSize{expand(), percent(1.f)})
                .with_transparent_bg()
                .with_label(dock.title)
                .with_alignment(TextAlignment::Left)
                .with_text_inset(12.f, 0.f)
                .with_ignore_pointer_events()
                .with_skip_tabbing(true));
      if (dock.collapsible) {
        using Dir = polyline::ChevronDirection;
        constexpr Dir toward[] = {Dir::Left, Dir::Right, Dir::Up, Dir::Down};
        constexpr Dir away[] = {Dir::Right, Dir::Left, Dir::Down, Dir::Up};
        const auto direction =
            (collapsed ? away : toward)[static_cast<size_t>(dock.edge)];
        const Color chevron = config.custom_text_color.value_or(ctx.theme.font);
        button(
            ctx, toggle_pair,
            part("_toggle", ComponentSize{pixels(32.f), percent(1.f)})
                .with_transparent_bg()
                .with_label("")
                .with_accessible(AccessibleRole::Button,
                                 fmt::format("{} {}", collapsed ? "Expand"
                                                                : "Collapse",
                                             dock.title.empty() ? "panel"
                                                                : dock.title))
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
              part("_body", ComponentSize{percent(1.f), expand()})
                  .with_flex_direction(FlexDirection::Column)
                  .with_overflow(Overflow::Hidden)
                  .with_transparent_bg());
      panel_body(body.ent());
    }
  };

  bool resized = false;
  auto build_divider = [&] {
    if (collapsed)
      return;
    auto bar_config =
        ComponentConfig{}.with_size(panel_size(dock.divider_thickness))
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
    // Right/bottom panels grow as the bar moves the other way.
    const float delta = bar.template as<float>() / scale;
    const float wanted =
        std::clamp(shown + (panel_first ? delta : -delta), min_size, cap);
    resized = wanted != shown;
    state.size = wanted;
    shown = wanted;
    // Left/top panels built already; resize in place to track the cursor.
    if (panel_built) {
      UIComponent &cmp = panel_built->template get<UIComponent>();
      if (vertical)
        cmp.set_desired_width(pixels(shown));
      else
        cmp.set_desired_height(pixels(shown));
    }
  };

  // Content does not clip: it owns its scrolling and overlays.
  auto build_content = [&] {
    auto content =
        div(ctx, content_pair,
            part("_content", ComponentSize{expand(), expand()})
                .with_flex_direction(FlexDirection::Column)
                .with_transparent_bg());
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

} // namespace imm
} // namespace ui
} // namespace afterhours
