#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <fstream>
#include <string>
#include <utility>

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


/// A stage and the geometry it was placed with.
///
/// `element` is the div to build into; `px()`/`size()` hand back the unit
/// this stage's children should be written in, so a screen does not have to
/// change its vocabulary when it stops letterboxing.
struct DesignStage {
  DesignStageGeometry geometry;
  ElementResult element;

  Entity &ent() const { return element.ent(); }
  UIComponent &cmp() const { return element.cmp(); }
  [[nodiscard]] Size px(float value) const { return geometry.px(value); }
  [[nodiscard]] ComponentSize size(float w, float h) const {
    return geometry.size(w, h);
  }
  // Screen pixels per stage unit, for the floats a Size cannot carry.
  [[nodiscard]] float scale() const { return geometry.scale; }
};

/// Build the centred 1280x720 stage a letterboxed screen draws into.
///
/// Everything inside can be written in design_px() and will keep its shape at
/// any aspect ratio, because the stage takes the bars and the units take one
/// uniform scale. That is the whole preamble screens used to hand-write:
///
/// ```cpp
/// auto stage = design_stage(ctx, mk(root));
/// button(ctx, mk(stage.ent(), 0),
///        ComponentConfig{}.with_design_size(850, 64)
///            .with_absolute_position(design_px(68), design_px(40))
///            .with_font_size(design_px(20)).with_label("Deploy"));
/// ```
///
/// StageScaling::Adaptive and ::NativePixels are the opt-outs, and they are
/// arguments here rather than a reason to leave the helper: an Adaptive
/// screen gets the whole window in logical pixels and reflows, a native one
/// gets screen pixels nothing scales. The call sets the context's scaling
/// mode to match, since children read the context rather than inheriting a
/// parent's mode, so build the stage before the screen that goes in it.
///
/// The config styles the stage div itself; its size and position are the
/// stage's, whatever the config said about them.
DesignStage design_stage(HasUIContext auto &ctx, EntityParent ep_pair,
                         StageScaling scaling = StageScaling::Letterboxed,
                         ComponentConfig config = ComponentConfig()) {
  const float screen_w = ctx.screen_width > 0.f
                             ? ctx.screen_width
                             : detail::measure_screen_dim(Axis::X);
  const float screen_h = ctx.screen_height > 0.f
                             ? ctx.screen_height
                             : detail::measure_screen_dim(Axis::Y);
  const DesignStageGeometry geometry =
      design_stage_geometry(screen_w, screen_h, scaling, ctx.theme.ui_scale);
  ctx.scaling_mode = scaling == StageScaling::Adaptive
                         ? ScalingMode::Adaptive
                         : ScalingMode::Proportional;
  config.with_size(scaling == StageScaling::Letterboxed
                       ? design_xy(DESIGN_WIDTH, DESIGN_HEIGHT)
                       : ComponentSize{percent(1.f), percent(1.f)})
      // The bars are screen pixels, not design units: they are what is left
      // over after the stage fits, so no stage unit can name them.
      .with_absolute_position(native_px(geometry.x), native_px(geometry.y))
      .with_scaling_mode(*ctx.scaling_mode);
  return {geometry, div(ctx, ep_pair, config)};
}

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
ElementResult hstack(HasUIContext auto &ctx, EntityParent ep_pair,
                     ComponentConfig config = ComponentConfig()) {
  config.with_flex_direction(FlexDirection::Row);
  if (config.size.is_default) {
    config.with_size(ComponentSize{percent(1.0f), children()});
  }
  return div(ctx, ep_pair, config);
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
ElementResult vstack(HasUIContext auto &ctx, EntityParent ep_pair,
                     ComponentConfig config = ComponentConfig()) {
  config.with_flex_direction(FlexDirection::Column);
  if (config.size.is_default) {
    config.with_size(ComponentSize{percent(1.0f), children()});
  }
  return div(ctx, ep_pair, config);
}

namespace detail {
/// Shared body for vsplit/hsplit.
template <size_t N>
std::array<ElementResult, N>
split_impl(HasUIContext auto &ctx, EntityParent ep_pair, FlexDirection dir,
           const Size (&sizes)[N], ComponentConfig config) {
  config.with_flex_direction(dir);
  // Fills its parent by default, unlike vstack/hstack which shrink-wrap.
  if (config.size.is_default)
    config.with_size(ComponentSize{percent(1.f), percent(1.f)});
  auto container = div(ctx, ep_pair, config);

  std::array<ElementResult, N> regions;
  for (size_t i = 0; i < N; i++)
    regions[i] = div(ctx, mk(container.ent(), static_cast<EntityID>(i)),
                     ComponentConfig{}.with_size(
                         dir == FlexDirection::Column
                             ? ComponentSize{percent(1.f), sizes[i]}
                             : ComponentSize{sizes[i], percent(1.f)}));
  return regions;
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
std::array<ElementResult, N>
vsplit(HasUIContext auto &ctx, EntityParent ep_pair, const Size (&sizes)[N],
       ComponentConfig config = ComponentConfig()) {
  return detail::split_impl(ctx, ep_pair, FlexDirection::Column, sizes,
                            std::move(config));
}

/// vsplit's row-major counterpart: sizes drive width, regions span the height.
///
/// ```cpp
/// auto [sidebar, content] = hsplit(ctx, mk(entity), {pixels(200), expand(1)});
/// ```
template <size_t N>
std::array<ElementResult, N>
hsplit(HasUIContext auto &ctx, EntityParent ep_pair, const Size (&sizes)[N],
       ComponentConfig config = ComponentConfig()) {
  return detail::split_impl(ctx, ep_pair, FlexDirection::Row, sizes,
                            std::move(config));
}


struct HasDividerDragState : BaseComponent {
  bool dragging = false;
  float grab_offset = 0.f; // cursor distance from the bar's near edge
  float last_origin = 0.f;
  float assumed_origin = 0.f;
};

/// A draggable separator bar. `axis` is the direction it MOVES in: Axis::X for
/// a vertical bar between a left and right pane, Axis::Y for a horizontal one
/// between a top and bottom. Sizes itself thin across that axis and full-length
/// along the other, and sets the matching resize cursor.
///
/// Truthy while it is away from where the cursor is holding it;
/// `.as<float>()` is that distance in the same space as rect(). The press
/// offset is remembered, so grabbing the bar off centre does not jump it and
/// a caller who clamped the last frame gets asked again rather than losing
/// the overshoot.
///
/// ```cpp
/// if (auto d = divider(ctx, mk(row.ent(), 1), Axis::X))
///   sidebar_width = std::clamp(sidebar_width + d.as<float>(), 120.f, 400.f);
/// ```
ElementResult divider(HasUIContext auto &ctx, EntityParent ep_pair, Axis axis,
                      ComponentConfig config = ComponentConfig()) {
  constexpr float default_thickness = 4.f;
  const bool moves_in_x = (axis == Axis::X);

  if (config.size.is_default)
    config.with_size(moves_in_x ? ComponentSize{pixels(default_thickness),
                                                percent(1.f)}
                                : ComponentSize{percent(1.f),
                                                pixels(default_thickness)});
  config.with_cursor(moves_in_x ? CursorType::ResizeH : CursorType::ResizeV);
  // Hit-testable through the config now (hanabi #287); a callback the
  // caller put on it stays theirs.
  config.with_draggable();

  auto elem = div(ctx, ep_pair, config);
  Entity &entity = elem.ent();
  const Size across = moves_in_x ? config.size.x_axis : config.size.y_axis;
  const float min_hit = ctx.theme.divider_min_hit_thickness;
  // The floor is screen pixels, so the thickness has to be too: a 4-unit
  // design divider on a half-size stage is 2px on screen and needs more pad
  // than its number suggests.
  const float across_px =
      resolves_without_tree(across.dim)
          ? resolve_to_pixels(across, ctx.screen_width,
                              entity.get<UIComponent>().resolved_scaling_mode,
                              ctx.theme.ui_scale, ctx.screen_height,
                              ctx.screen_width)
          : min_hit;
  if (!config.hit_expand.has_value() && across_px < min_hit) {
    const float pad = (min_hit - across_px) / 2.f;
    HasHitExpand &expand = entity.addComponentIfMissing<HasHitExpand>();
    expand.pad_x = moves_in_x ? pad : 0.f;
    expand.pad_y = moves_in_x ? 0.f : pad;
  }
  // The movement is read off `down` on the next build pass, so the caller
  // can act on it in normal control flow rather than inside a lambda.
  // Where the press landed on the bar, remembered for the whole drag. The
  // bar used to report raw mouse delta, which has no memory of a clamp:
  // drag a pane past its limit and the first pixel back moved it again, even
  // though the cursor was still well past the limit. Reporting how far the
  // bar is from where the cursor is holding it does remember, and it also
  // means grabbing the 12px hit band five pixels off the drawn line does not
  // jump the line under the cursor.
  auto &drag = entity.addComponentIfMissing<HasDividerDragState>();
  const auto layout_pos = ui::detail::pointer_in_layout(
      entity, {ctx.mouse.pos.x, ctx.mouse.pos.y});
  const auto layout_press = ui::detail::pointer_in_layout(
      entity, {ctx.mouse.press_pos.x, ctx.mouse.press_pos.y});
  RectangleType world = entity.get<UIComponent>().rect();
  if (!layout_pos) {
    if (entity.has<HasUIModifiers>())
      world = entity.get<HasUIModifiers>().apply_modifier(world);
    world = ui::detail::apply_ancestor_transform(entity, world);
  }
  const Vector2Type pointer = layout_pos.value_or(
      ui::detail::pointer_in_entity_space(
          entity, {ctx.mouse.pos.x, ctx.mouse.pos.y}));
  const Vector2Type pressed = layout_press.value_or(
      ui::detail::pointer_in_entity_space(
          entity, {ctx.mouse.press_pos.x, ctx.mouse.press_pos.y}));
  const float origin = moves_in_x ? world.x : world.y;
  const float pos = moves_in_x ? pointer.x : pointer.y;
  const float press = moves_in_x ? pressed.x : pressed.y;
  float moved = 0.f;
  if (entity.get<HasDragListener>().down) {
    if (!drag.dragging) {
      drag.dragging = true;
      drag.grab_offset = press - origin;
      drag.last_origin = drag.assumed_origin = origin;
    }
    // Layout runs after the build that changes the caller's size, so the
    // next build can still see the old rect. Don't report that movement
    // twice; once the rect does move, a clamp becomes the real origin.
    if (origin != drag.last_origin) {
      drag.last_origin = drag.assumed_origin = origin;
    }
    const float desired = pos - drag.grab_offset;
    moved = desired - drag.assumed_origin;
    drag.assumed_origin = desired;
  } else {
    drag.dragging = false;
  }
  return ElementResult{moved != 0.f, entity, moved};
}


/// A static rule, the non-draggable sibling of divider(): `axis` is the
/// direction the line runs, so Axis::X is a horizontal rule (full width,
/// 1px tall) and Axis::Y a vertical one. Colour is the theme's subtle
/// border unless the config sets one.
ElementResult divider_line(HasUIContext auto &ctx, EntityParent ep_pair,
                           Axis axis,
                           ComponentConfig config = ComponentConfig()) {
  const bool horizontal = (axis == Axis::X);
  if (config.size.is_default)
    config.with_size(horizontal ? ComponentSize{percent(1.f), pixels(1.f)}
                                : ComponentSize{pixels(1.f), percent(1.f)});
  if (config.color_usage == Theme::Usage::Default &&
      !config.custom_color.has_value())
    config.with_custom_background(ctx.theme.subtle_border());
  return div(ctx, ep_pair, config);
}


/// A small rounded readout chip, the value shown next to a slider or
/// stepper. Sizes to its text with 12px of horizontal padding; 28px tall.
/// Text is centred unless the caller picks an alignment.
ElementResult value_pill(HasUIContext auto &ctx, EntityParent ep_pair,
                         const std::string &text,
                         ComponentConfig config = ComponentConfig()) {
  if (!text.empty())
    config.with_label(text);
  if (config.label_alignment == TextAlignment::None)
    config.with_alignment(TextAlignment::Center);
  if (config.size.is_default)
    config.with_size(ComponentSize{children(), pixels(28.f)});
  if (!config.has_padding() && !config.padding_explicitly_set)
    config.with_padding(Padding::horizontal(pixels(12.f)));
  if (!config.corner_radius.has_value() && !config.corner_radii.has_value())
    config.with_pill();
  if (config.color_usage == Theme::Usage::Default &&
      !config.custom_color.has_value())
    config.with_color_usage(Theme::Usage::Surface);
  config.with_align_items(AlignItems::Center)
      .with_justify_content(JustifyContent::Center);
  return div(ctx, ep_pair, config);
}


/// A compact settings column: rows added with settings_row() stack with
/// no gap; each row carries its own divider.
ElementResult settings_list(HasUIContext auto &ctx, EntityParent ep_pair,
                            ComponentConfig config = ComponentConfig()) {
  config.flex_direction = FlexDirection::Column;
  if (config.size.is_default)
    config.with_size(ComponentSize{percent(1.f), children()});
  return div(ctx, ep_pair, config);
}

/// One settings row: the label on the left, and the returned element is
/// the right-aligned value area the caller parents its control into. A
/// divider_line sits under the row.
ElementResult settings_row(HasUIContext auto &ctx, EntityParent ep_pair,
                           const std::string &label,
                           ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);
  config.flex_direction = FlexDirection::Column;
  if (config.size.is_default)
    config.with_size(ComponentSize{percent(1.f), children()});
  div(ctx, ep_pair, config);
  auto line = div(ctx, mk(entity, 0),
                  ComponentConfig{}
                      .with_size(ComponentSize{percent(1.f), pixels(36.f)})
                      .with_flex_direction(FlexDirection::Row)
                      .with_align_items(AlignItems::Center));
  div(ctx, mk(line.ent(), 0),
      ComponentConfig{}
          .with_label(label)
          .with_size(ComponentSize{children(), pixels(36.f)})
          .with_align_items(AlignItems::Center));
  auto value = div(ctx, mk(line.ent(), 1),
                   ComponentConfig{}
                       .with_size(ComponentSize{expand(), pixels(36.f)})
                       .with_flex_direction(FlexDirection::Row)
                       .with_justify_content(JustifyContent::FlexEnd)
                       .with_align_items(AlignItems::Center));
  divider_line(ctx, mk(entity, 1), Axis::X);
  return value;
}


struct HasSplitPaneState : BaseComponent {
  motion::AnimatedValue<float> displayed;
  bool primed = false;
};

namespace detail {
/// Shared body for hsplit_pane/vsplit_pane.
std::array<ElementResult, 3>
split_pane_impl(HasUIContext auto &ctx, EntityParent ep_pair, FlexDirection dir,
                float &ratio, ComponentConfig config, float min_ratio,
                float max_ratio) {
  const bool row = (dir == FlexDirection::Row);
  config.with_flex_direction(dir);
  if (config.size.is_default)
    config.with_size(ComponentSize{percent(1.f), percent(1.f)});
  auto container = div(ctx, ep_pair, config);

  ratio = std::clamp(ratio, min_ratio, max_ratio);
  const auto region_size = [row](Size along) {
    return row ? ComponentSize{along, percent(1.f)}
               : ComponentSize{percent(1.f), along};
  };

  // Opt-in: a ratio the code sets is a goal, not a jump. The track lives on
  // the container rather than in HasTracks, or AdvanceTracks and the build
  // pass would both advance it in an app that includes ui_motion.
  float shown = ratio;
  HasSplitPaneState *pane_state = nullptr;
  if (const RatioMotion *rm = extensions_of<RatioMotion>(config)) {
    pane_state =
        &container.ent().template addComponentIfMissing<HasSplitPaneState>();
    if (!pane_state->primed) {
      pane_state->primed = true;
      pane_state->displayed.snap(ratio);
    }
    pane_state->displayed.set(
        ratio, motion::ease(std::max(rm->seconds, 0.f),
                            motion::ease_in_out_strong()));
    pane_state->displayed.advance(std::isfinite(ctx.dt)
                                      ? motion::scaled_dt(std::max(ctx.dt, 0.f))
                                      : 0.f);
    shown = std::clamp(pane_state->displayed.value(), min_ratio, max_ratio);
  }

  auto first = div(ctx, mk(container.ent(), 0),
                   ComponentConfig{}.with_size(region_size(percent(shown))));
  auto bar = divider(ctx, mk(container.ent(), 1), row ? Axis::X : Axis::Y);
  auto second = div(ctx, mk(container.ent(), 2),
                    ComponentConfig{}.with_size(region_size(expand(1.f))));

  // The container's rect is last frame's, which is all there is during the
  // build pass and is zero on the very first frame. Resize the first region in
  // place rather than waiting for the next frame, so the bar tracks the cursor.
  const Rectangle box = container.cmp().rect();
  const float extent = row ? box.width : box.height;
  if (bar.ent().template get<HasDragListener>().down && extent > 0.f) {
    // A drag is 1:1, and grabbing a pane mid-glide takes it over from where
    // it visibly is rather than from the goal it had not reached.
    // Clamped here rather than by the caller after the fact: the in place
    // resize below uses this value, so a caller clamping afterwards left the
    // layout showing the overshoot and the bar bounced every frame of a drag
    // past its limit.
    ratio = std::clamp(shown + (bar.template as<float>() / extent), min_ratio,
                       max_ratio);
    if (pane_state)
      pane_state->displayed.snap(ratio);
    UIComponent &cmp = first.cmp();
    if (row)
      cmp.set_desired_width(percent(ratio));
    else
      cmp.set_desired_height(percent(ratio));
  }

  return {first, bar, second};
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
hsplit_pane(HasUIContext auto &ctx, EntityParent ep_pair, float &ratio,
            ComponentConfig config = ComponentConfig(), float min_ratio = 0.f,
            float max_ratio = 1.f) {
  return detail::split_pane_impl(ctx, ep_pair, FlexDirection::Row, ratio,
                                 std::move(config), min_ratio, max_ratio);
}

/// vsplit's stacked counterpart: `ratio` is the top region's share of the
/// container height. Returns {top, divider, bottom}.
std::array<ElementResult, 3>
vsplit_pane(HasUIContext auto &ctx, EntityParent ep_pair, float &ratio,
            ComponentConfig config = ComponentConfig(), float min_ratio = 0.f,
            float max_ratio = 1.f) {
  return detail::split_pane_impl(ctx, ep_pair, FlexDirection::Column, ratio,
                                 std::move(config), min_ratio, max_ratio);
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
ElementResult spacer(HasUIContext auto &ctx, EntityParent ep_pair,
                     ComponentConfig config = ComponentConfig()) {
  if (config.size.is_default) {
    config.with_size(ComponentSize{expand(), expand()});
  }
  config.with_color_usage(Theme::Usage::None).with_skip_tabbing(true);
  return div(ctx, ep_pair, config);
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
ElementResult tray(HasUIContext auto &ctx, EntityParent ep_pair,
                   ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  init_component(ctx, ep_pair, config, ComponentType::Tray, false, "tray");

  // Tray root is a tab stop
  entity.addComponentIfMissing<HasClickListener>([](Entity &) {});
  // Add tray state
  entity.addComponentIfMissing<HasTray>();
  // The tray owns its own arrow keys: otherwise process_tabbing consumes
  // WidgetDown nine systems before HandleTrayNavigation looks for it, and a
  // Column tray -- every dropdown's option list -- cannot be navigated at all.
  entity.addComponentIfMissing<ConsumesDirectionalInput>();

  return ElementResult{false, entity};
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
ElementResult alert(HasUIContext auto &ctx, EntityParent ep_pair,
                    std::string_view message, ComponentConfig config = {},
                    AlertLevel level = AlertLevel::Info,
                    bool dismissible = true) {
  auto [entity, parent] = deref(ep_pair);
  const Color LEVEL_COLOR = alert_level_color(ctx.theme, level);
  const std::string TITLE = config.label;
  const bool HAS_TITLE = !TITLE.empty();
  const bool DISABLED = config.disabled;

  if (config.size.is_default)
    config.with_size(ComponentSize{percent(1.f), children()});
  config.with_flex_direction(FlexDirection::Row)
      .with_align_items(AlignItems::Center)
      .with_justify_content(JustifyContent::FlexStart);
  if (!config.has_padding() && !config.padding_explicitly_set)
    config.with_padding(Padding::all(DefaultSpacing::resolve(12.f)));
  if (config.flex_gap.value == 0.f)
    config.with_gap(DefaultSpacing::resolve(12.f));
  if (config.color_usage == Theme::Usage::Default &&
      !config.custom_color.has_value())
    config.with_custom_background(
        colors::mix(ctx.theme.surface, LEVEL_COLOR, 0.22f));
  if (!config.has_border())
    config.with_border_left(LEVEL_COLOR, DefaultSpacing::resolve(4.f));
  const std::string ACCESSIBLE_VALUE = fmt::format(
      "{}: {}", alert_level_name(level),
      HAS_TITLE ? fmt::format("{} {}", TITLE, message)
                : std::string(message));
  config.with_accessible(AccessibleRole::Text,
                         HAS_TITLE ? TITLE : std::string("alert"))
      .with_accessible_value(ACCESSIBLE_VALUE);
  config.label = "";
  if (config.debug_name.empty())
    config.with_debug_name("alert");
  init_component(ctx, ep_pair, config, ComponentType::Alert, false, "alert");

  div(ctx, mk(entity, 0),
      ComponentConfig::inherit_from(config, "alert_icon")
          .without_border()
          .with_disabled(false)
          .with_label(std::string(alert_level_glyph(level)))
          .with_size(ComponentSize{DefaultSpacing::resolve(28.f), DefaultSpacing::resolve(28.f)})
          .with_custom_background(LEVEL_COLOR)
          .with_custom_text_color(colors::auto_text_color(
              LEVEL_COLOR, ctx.theme.font, ctx.theme.darkfont))
          .with_auto_text_color(false)
          .with_pill()
          .with_alignment(TextAlignment::Center)
          .with_align_items(AlignItems::Center)
          .with_justify_content(JustifyContent::Center)
          .with_debug_name("alert_icon")
          .with_ignore_pointer_events());

  auto text_column =
      div(ctx, mk(entity, 1),
          ComponentConfig{}
              .with_size(ComponentSize{expand(1.f), children()})
              .with_flex_direction(FlexDirection::Column)
              .with_background(Theme::Usage::None)
              .with_debug_name("alert_text"));
  // Text inherits the caller and sizes to itself. Fresh labels pinned both
  // lines at the 50px component default and clipped anything longer.
  const auto text_config = [&](const char *name) {
    auto cfg = ComponentConfig::inherit_from(config, name)
                   .without_border()
                   .with_disabled(false)
                   .with_alignment(TextAlignment::Left)
                   .with_size(ComponentSize{percent(1.f), Size{Dim::Text}})
                   .with_text_overflow(TextOverflow::Wrap)
                   .with_background(Theme::Usage::None)
                   .with_debug_name(name);
    if (cfg.font_size_is_default)
      cfg.with_font_size(UIStylingDefaults::get().default_font_size);
    return cfg;
  };
  int text_index = 0;
  if (HAS_TITLE)
    label(ctx, mk(text_column.ent(), text_index++), TITLE,
          text_config("alert_title"));
  label(ctx, mk(text_column.ent(), text_index), std::string(message),
        text_config("alert_message"));

  bool dismissed = false;
  if (dismissible) {
    auto close =
        div(ctx, mk(entity, 2),
            ComponentConfig::inherit_from(config, "alert_close")
                .without_border()
                .with_disabled(false)
                .with_label("x")
                .with_size(ComponentSize{DefaultSpacing::resolve(32.f), DefaultSpacing::resolve(32.f)})
                .with_background(Theme::Usage::None)
                .with_alignment(TextAlignment::Center)
                .with_align_items(AlignItems::Center)
                .with_justify_content(JustifyContent::Center)
                .with_accessible(AccessibleRole::Button, "Dismiss alert")
                .with_debug_name("alert_close"));
    if (!DISABLED) {
      close.ent().template addComponentIfMissing<HasClickListener>(
          [](Entity &) {});
      dismissed = close.ent().template get<HasClickListener>().down;
    }
  }
  return ElementResult{dismissed, entity};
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
separator(HasUIContext auto &ctx, EntityParent ep_pair,
          SeparatorOrientation orientation = SeparatorOrientation::Horizontal,
          ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  // Use styling defaults if available, otherwise use resolution-scaled default
  // Default: 1/4 of tiny spacing (8px/4 = 2px at 720p baseline)
  auto &styling_defaults = UIStylingDefaults::get();
  Size separator_thickness = h720(8.0f * 0.25f); // 2px at 720p

  if (auto def =
          styling_defaults.find_component_config(ComponentType::Separator)) {
    // Use configured thickness from styling defaults
    if (!def->size.is_default) {
      separator_thickness = orientation == SeparatorOrientation::Horizontal
                                ? def->size.y_axis
                                : def->size.x_axis;
    }
  }

  // Set default size based on orientation
  if (config.size.is_default) {
    if (orientation == SeparatorOrientation::Horizontal) {
      // Horizontal: fill width, thin height
      config.with_size(ComponentSize{percent(1.0f), separator_thickness});
    } else {
      // Vertical: thin width, fill height
      config.with_size(ComponentSize{separator_thickness, percent(1.0f)});
    }
  }

  // Default to Secondary color for subtle appearance if not specified
  if (config.color_usage == Theme::Usage::Default) {
    config.with_background(Theme::Usage::Secondary);
  }

  // Add small default margin if none specified
  if (!config.has_margin()) {
    if (orientation == SeparatorOrientation::Horizontal) {
      config.with_margin(Margin{.top = DefaultSpacing::small(),
                                .bottom = DefaultSpacing::small()});
    } else {
      config.with_margin(Margin{.left = DefaultSpacing::small(),
                                .right = DefaultSpacing::small()});
    }
  }

  // If there's a label, create a labeled separator: [line] Label [line]
  if (!config.label.empty()) {
    std::string label_text = config.label;
    config.label = ""; // Clear label from main container

    // Container should use Row layout for horizontal, Column for vertical
    config.with_flex_direction(orientation == SeparatorOrientation::Horizontal
                                   ? FlexDirection::Row
                                   : FlexDirection::Column);
    config.with_background(Theme::Usage::None);

    // Adjust container size to fit content
    if (orientation == SeparatorOrientation::Horizontal) {
      config.with_size(ComponentSize{percent(1.0f), children()});
    } else {
      config.with_size(ComponentSize{children(), percent(1.0f)});
    }

    init_component(ctx, ep_pair, config, ComponentType::Separator, false,
                   "separator_labeled");

    // Create line - label - line structure
    auto line_size = orientation == SeparatorOrientation::Horizontal
                         ? ComponentSize{percent(0.3f), separator_thickness}
                         : ComponentSize{separator_thickness, percent(0.3f)};

    // First line
    div(ctx, mk(entity),
        ComponentConfig::inherit_from(config, "separator_line_1")
            .with_size(line_size)
            .with_background(Theme::Usage::Secondary)
            .with_margin(Margin{}));

    // Label in the middle
    div(ctx, mk(entity),
        ComponentConfig::inherit_from(config, "separator_label")
            .with_size(ComponentSize{children(), children()})
            .with_label(label_text)
            .with_background(Theme::Usage::None)
            .with_padding(Padding{.left = DefaultSpacing::small(),
                                  .right = DefaultSpacing::small()})
            .with_margin(Margin{}));

    // Second line
    div(ctx, mk(entity),
        ComponentConfig::inherit_from(config, "separator_line_2")
            .with_size(line_size)
            .with_background(Theme::Usage::Secondary)
            .with_margin(Margin{}));

    return {false, entity};
  }

  // Simple separator line (no label)
  config.with_skip_tabbing(true); // Separators shouldn't be focusable
  init_component(ctx, ep_pair, config, ComponentType::Separator, false,
                 "separator");

  return {false, entity};
}


template <typename Container>
ElementResult icon_row(HasUIContext auto &ctx, EntityParent ep_pair,
                       afterhours::texture_manager::Texture spritesheet,
                       const Container &frames, float scale = 1.f,
                       ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  if (config.debug_name.empty())
    config.with_debug_name("icon_row");
  auto row = hstack(ctx, ep_pair, config);

  size_t i = 0;
  for (const auto &frame : frames) {
    auto icon_width = pixels(frame.width * scale);
    auto icon_height = pixels(frame.height * scale);

    sprite(ctx, mk(row.ent(), static_cast<int>(i)), spritesheet, frame,
           ComponentConfig::inherit_from(config)
               .with_image_alignment(
                   afterhours::texture_manager::HasTexture::Alignment::Center)
               .with_size(ComponentSize{icon_width, icon_height})
               .with_skip_grid_snap(config.skip_grid_snap)
               .with_debug_name(fmt::format("icon_row_item_{}", i)));
    i++;
  }

  return {false, row.ent()};
}


} // namespace imm

} // namespace ui

} // namespace afterhours
