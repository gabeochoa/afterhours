#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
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
#include "imm_layout.h"

namespace afterhours {

namespace ui {

namespace imm {

ElementResult button(HasUIContext auto &ctx, EntityParent ep_pair,
                     ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  // Outline & Ghost: transparent bg, readable text; Outline also adds a border
  if (config.button_variant != ButtonVariant::Filled) {
    Color original_bg = config.resolve_background_color(ctx.theme);
    config.with_custom_background(colors::transparent())
        .with_auto_text_color(false)
        .with_custom_text_color(ctx.theme.font);

    if (config.button_variant == ButtonVariant::Outline &&
        !config.has_border()) {
      config.with_border(original_bg, h720(2.0f));
    }
  }

  // A send circle is mostly icon: padding would leave a 38px circle an
  // 11px content box and overflow the arrow it exists for. An icon beside
  // words does want the spacing, or it sits on the rounded corner.
  if (config.icon_draw && config.label.empty() &&
      config.styled_label.empty() && !config.padding_explicitly_set)
    config.with_padding(Padding{});
  else if (config.has_icon())
    detail::pad_button_if_unset(config);

  init_component(ctx, ep_pair, config, ComponentType::Button, true, "button");

  // Apply flex-direction specifically for buttons so they can drive wrapping
  // TODO: this is a hack to get buttons to wrap. We should find a better way
  // to do this.
  entity.get<UIComponent>().flex_direction = config.flex_direction;

  // For icon+text buttons, create child elements for icon and label
  if (config.has_icon()) {
    // Set up row layout for icon + text
    entity.get<UIComponent>().flex_direction =
        (config.icon_position == IconPosition::Left ||
         config.icon_position == IconPosition::Right)
            ? FlexDirection::Row
            : FlexDirection::Column;

    // A drawn icon has no atlas cell to measure, so it starts square at
    // 16px and the fit below scales it to the button like a texture's.
    float icon_w =
        config.icon_source_rect ? config.icon_source_rect->width : 16.f;
    float icon_h =
        config.icon_source_rect ? config.icon_source_rect->height : 16.f;
    if (config.icon_size.has_value()) {
      float screen_height = 720.f;
      if (auto *pcr = EntityHelper::get_singleton_cmp<
              window_manager::ProvidesCurrentResolution>()) {
        screen_height = static_cast<float>(pcr->current_resolution.height);
      }
      icon_w = resolve_to_pixels(config.icon_size->x_axis, screen_height);
      icon_h = resolve_to_pixels(config.icon_size->y_axis, screen_height);
    } else if ((config.size.y_axis.dim == Dim::Pixels ||
                config.size.y_axis.dim == Dim::ScreenPercent) &&
               icon_h > 0.f) {
      float screen_height = 720.f;
      if (auto *pcr = EntityHelper::get_singleton_cmp<
              window_manager::ProvidesCurrentResolution>()) {
        screen_height = static_cast<float>(pcr->current_resolution.height);
      }
      const float button_h = resolve_to_pixels(config.size.y_axis,
                                               screen_height);
      const float fit = button_h * 0.6f;
      icon_w *= fit / icon_h;
      icon_h = fit;
    }

    auto make_icon = [&](int child_id) {
      ComponentConfig icon_config =
          ComponentConfig{}
              .with_size(ComponentSize{pixels(icon_w), pixels(icon_h)})
              .with_self_align(SelfAlign::Center)
              .with_skip_tabbing(true)
              .with_ignore_pointer_events()
              .with_debug_name("btn_icon");
      if (!config.icon_draw) {
        sprite(ctx, mk(entity, child_id), config.icon_texture.value(),
               config.icon_source_rect.value(), icon_config);
        return;
      }
      // The colour an icon-only button would have given its label, resolved
      // now because a button with no label never grows a HasLabel to ask
      // later. With a label, the draw reads the label's own answer instead,
      // so the two cannot drift apart.
      Color build_color = ctx.theme.font;
      if (config.text_color_usage == Theme::Usage::Custom &&
          config.custom_text_color.has_value())
        build_color = config.custom_text_color.value();
      else if (Theme::is_valid(config.text_color_usage))
        build_color = ctx.theme.from_usage(config.text_color_usage);
      else if (config.auto_text_color)
        build_color = colors::auto_text_color(
            config.resolve_background_color(ctx.theme), ctx.theme.font,
            ctx.theme.darkfont);
      const EntityID control_id = entity.id;
      const IconDrawFn draw = config.icon_draw;
      icon_config.with_transparent_bg().with_on_draw_fg(
          [&ctx, control_id, draw,
           build_color](const RenderPrimitive::DrawContext &d) {
            IconDrawContext icon;
            icon.rect = d.rect;
            icon.scale = d.scale;
            icon.color = build_color;
            icon.hovered = ctx.is_hot(control_id);
            icon.pressed = ctx.is_active(control_id);
            icon.focused = ctx.has_focus(control_id);
            if (auto opt = UICollectionHolder::getEntityForID(control_id);
                opt.valid()) {
              Entity &control = opt.asE();
              icon.disabled = control.has<IsDisabled>();
              if (control.has<HasLabel>())
                icon.color = ui::detail::resolve_label_color(
                    control.get<HasLabel>(), ctx.theme);
              else if (icon.disabled)
                icon.color = colors::darken(build_color, 0.5f);
              // A click listener knows about keyboard activation too,
              // which the pointer's active id does not.
              if (control.has<HasClickListener>() &&
                  control.get<HasClickListener>().down)
                icon.pressed = true;
            }
            draw(icon);
          });
      div(ctx, mk(entity, child_id), icon_config);
    };

    // The label is not a child, so child index cannot order it against one.
    make_icon(0);
    // An icon with words beside it goes to its side. A drawn icon alone is
    // the button, so it centres; texture icons keep the alignment existing
    // callers already compensated for.
    const bool drawn_alone = static_cast<bool>(config.icon_draw) &&
                             config.label.empty() &&
                             config.styled_label.empty();
    entity.get<UIComponent>().justify_content =
        drawn_alone ? JustifyContent::Center
                    : config.icon_position == IconPosition::Right
                          ? JustifyContent::FlexEnd
                          : JustifyContent::FlexStart;
    if (drawn_alone)
      entity.get<UIComponent>().align_items = AlignItems::Center;
  }

  entity.addComponentIfMissing<HasClickListener>([](Entity &) {});

  return ElementResult{entity.get<HasClickListener>().down, entity};
}


template <typename Container>
ElementResult button_group(HasUIContext auto &ctx, EntityParent ep_pair,
                           const Container &labels,
                           ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  if (labels.empty())
    return {false, entity, -1};

  const bool size_default = config.size.is_default;
  auto max_height = config.size.y_axis;
  auto max_width = config.size.x_axis;
  if (size_default) {
    config.size.y_axis = children(max_height.value);
    config.size.x_axis = children(max_width.value);
  }

  init_component(ctx, ep_pair, config, ComponentType::ButtonGroup, false,
                 "button_group");

  // For Row: divide width among buttons
  // For Column: use percent(1.0f) width to fill parent (avoids hardcoded 200px)
  if (config.flex_direction == FlexDirection::Row) {
    if (max_width.dim == Dim::Pixels) {
      config.size.x_axis = pixels(max_width.value / labels.size());
    } else if (max_width.dim == Dim::Percent ||
               max_width.dim == Dim::ScreenPercent) {
      config.size.x_axis = max_width;
      config.size.x_axis.value /= labels.size();
    } else {
      config.size.x_axis = max_width;
    }
    config.size.y_axis = max_height;
  } else {
    config.size.x_axis = percent(1.0f);
    config.size.y_axis = size_default ? children(max_height.value) : max_height;
  }

  entity.get<UIComponent>().flex_direction = config.flex_direction;

  bool clicked = false;
  int value = -1;
  for (size_t i = 0; i < labels.size(); ++i) {
    if (button(
            ctx, mk(entity, i),
            ComponentConfig::inherit_from(config,
                                          fmt::format("button group {}", i))
                .with_size(config.size)
                .with_label(i < labels.size() ? std::string(labels[i]) : ""))) {
      clicked = true;
      value = static_cast<int>(i);
    }
  }

  return {clicked, entity, value};
}


ElementResult checkbox(HasUIContext auto &ctx, EntityParent ep_pair,
                       bool &value,
                       ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  HasCheckboxState &state =
      init_state<HasCheckboxState>(entity, [&](auto &) {}, value);
  state.on = value;

  const auto indicator_alignment = config.label_alignment;
  auto label = config.label;
  config.label = "";

  // Row layout for label + toggle side-by-side
  config.with_flex_direction(FlexDirection::Row)
      .with_align_items(AlignItems::Center)
      .with_no_wrap();
  init_component(ctx, ep_pair, config, ComponentType::Div, false,
                 "checkbox_row");

  entity.template addComponentIfMissing<FocusClusterRoot>();

  // Resolve responsive defaults for sizing
  if (config.size.is_default) {
    auto &styling_defaults = UIStylingDefaults::get();
    if (auto def =
            styling_defaults.find_component_config(ComponentType::Checkbox)) {
      config.size = def->size;
    } else {
      config.size = ComponentSize(pixels(default_component_size.x),
                                  children(default_component_size.y));
    }
  }

  bool has_label_child = !label.empty();
  bool label_clicked = false;
  bool user_specified_corners = config.rounded_corners.has_value();

  // Helper: resolve color_usage for child components
  auto apply_color = [&](ComponentConfig &child_config) {
    if (config.color_usage == Theme::Usage::Default) {
      child_config.with_color_usage(Theme::Usage::Primary);
    } else {
      child_config.with_color_usage(config.color_usage);
      if (config.color_usage == Theme::Usage::Custom &&
          config.custom_color.has_value()) {
        child_config.with_custom_background(config.custom_color.value());
      }
    }
  };

  if (has_label_child) {
    config.size = config.size.scale_x(0.5f);

    auto label_config =
        ComponentConfig::inherit_from(
            config, fmt::format("checkbox label {}", config.debug_name))
            .with_size(config.size)
            .with_label(label);
    apply_color(label_config);

    if (!user_specified_corners) {
      label_config.with_rounded_corners(RoundedCorners().right_sharp());
    }

    Entity &label_ent = div(ctx, mk(entity), label_config).ent();
    label_ent.template addComponentIfMissing<InFocusCluster>();
    // A checkbox's label is part of its hit target; only the indicator was.
    if (auto *listener = label_ent.template toggleComponent<HasClickListener>(
            !config.disabled, [](Entity &) {})) {
      // Indicator is the tab stop; the label is only a hit target.
      label_ent.template addComponentIfMissing<SkipWhenTabbing>();
      if (listener->down) {
        state.on = !state.on;
        label_clicked = true;
      }
    }
  }

  // Build toggle button config with checkbox visual defaults
  auto toggle_config =
      ComponentConfig::inherit_from(
          config, fmt::format("checkbox indiv from {}", config.debug_name))
          .with_size(config.size);
  apply_color(toggle_config);
  // The row's height is the caller's intent: a fixed size, or the
  // preferred value of a children() height. The toggle is a button, so a
  // registered Button padding (or the caller's own) can still take its
  // height past that intent and overflow the row (kart's "Layout overflow"
  // warning, child 76.7px in a 50px row, back when the padding was the
  // library's idea). Pin it to the intent; a pure children() intent (no
  // value) leaves it auto.
  if ((config.size.y_axis.dim == Dim::Children ||
       config.size.y_axis.dim == Dim::Pixels) &&
      config.size.y_axis.value > 0.f)
    toggle_config.with_size(
        {toggle_config.size.x_axis, pixels(config.size.y_axis.value)});
  toggle_config.label_alignment = indicator_alignment;
  toggle_config.text_color_usage = config.text_color_usage;
  toggle_config.text_inset = config.text_inset;

  if (!user_specified_corners) {
    if (has_label_child) {
      toggle_config.with_rounded_corners(RoundedCorners().left_sharp());
    }
    // No-label case: keep default rounded corners from theme (no override)
  }

  if (!toggle_config.has_text_color_override()) {
    toggle_config.with_auto_text_color(true);
  }

  auto toggle_pair = mk(entity);
  auto &indicator = deref(toggle_pair).first;
  indicator.template addComponentIfMissing<HasLabel>();
  auto toggle_result =
      primitive::toggle_button(ctx, toggle_pair, toggle_config, state.on);
  indicator.template addComponentIfMissing<InFocusCluster>();
  const auto &text = state.on ? config.checkbox_checked_indicator
                              : config.checkbox_unchecked_indicator;
  indicator.template get<HasLabel>().set_label(text.value_or(""));
  indicator.template toggleComponent<HasCheckboxMark>(
      state.on && !text.has_value());

  if (toggle_result || label_clicked) {
    state.changed_since = true;
  }

  detail::apply_accessibility(entity, config, AccessibleRole::Checkbox, label,
                                state.on ? "on" : "off");
  value = state.on;
  ElementResult result{state.changed_since, entity, value};
  state.changed_since = false;
  return result;
}

template <size_t Size>
ElementResult
checkbox_group(HasUIContext auto &ctx, EntityParent ep_pair,
               std::bitset<Size> &values,
               const std::array<std::string_view, Size> &labels = {{}},
               std::pair<int, int> min_max = {-1, -1},
               ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  auto max_height = config.size.y_axis;
  config.size.y_axis = children();
  init_component(ctx, ep_pair, config, ComponentType::CheckboxGroup, false,
                 "checkbox_group");
  config.size.y_axis = max_height;

  int count = (int)values.count();

  const auto should_disable = [min_max, count](bool value) -> bool {
    // we should disable, if not checked and we are at the cap
    bool at_cap = !value && min_max.second != -1 && count >= min_max.second;
    // we should disable, if checked and we are at the min
    bool at_min = value && min_max.first != -1 && count <= min_max.first;
    return at_cap || at_min;
  };

  bool changed = false;
  for (size_t i = 0; i < values.size(); ++i) {
    bool value = values.test(i);

    if (checkbox(
            ctx, mk(entity, i), value,
            ComponentConfig::inherit_from(config,
                                          fmt::format("checkbox row {}", i))
                .with_size(config.size)
                .with_label(i < labels.size() ? std::string(labels[i]) : "")
                .with_color_usage(Theme::Usage::None)
                .with_flex_direction(FlexDirection::Row)
                .with_disabled(should_disable(value))
                .with_render_layer(config.render_layer))) {
      changed = true;
      if (value)
        values.set(i);
      else
        values.reset(i);
    }
  }

  return {changed, entity, values};
}


/// Radio button group - single-select with circular indicators
/// Note: Parent should have FlexDirection::Column for vertical layout
template <size_t N>
ElementResult radio_group(HasUIContext auto &ctx, EntityParent ep_pair,
                          const std::array<std::string_view, N> &labels,
                          size_t &selected_index,
                          ComponentConfig config = ComponentConfig()) {
  bool changed = false;

  detail::clamp_selection_index(selected_index, N, "radio_group");

  // Wrap in a tray for single-tab-stop, arrow-key navigation
  auto t =
      tray(ctx, ep_pair,
           ComponentConfig{}
               .with_size(config.size.x_axis.value > 0
                              ? ComponentSize{config.size.x_axis, children()}
                              : ComponentSize{percent(1.0f), children()})
               .with_flex_direction(FlexDirection::Column)
               .with_debug_name(config.debug_name.empty()
                                    ? "radio_tray"
                                    : config.debug_name));

  // Circle dimensions - use MIN_TOUCH_TARGET for accessible touch area
  // The visual circle is smaller but the touch target meets accessibility
  // requirements
  constexpr float touch_target_sz = MIN_TOUCH_TARGET;
  constexpr float visual_circle_sz = 24.0f; // Visual size of the radio circle
  constexpr float dot_sz = 14.0f;
  constexpr float border_w = 2.0f;

  for (size_t i = 0; i < N; ++i) {
    bool is_selected = (i == selected_index);

    // Row button - transparent, for click handling
    // Ensure minimum touch target height
    auto row_size = config.size;
    if (row_size.y_axis.dim == Dim::Pixels &&
        row_size.y_axis.value < touch_target_sz) {
      row_size.y_axis = pixels(touch_target_sz);
    }
    auto row = button(ctx, mk(t.ent(), 100 + i),
                      ComponentConfig{}
                          .with_size(row_size)
                          .with_label("")
                          .with_color_usage(Theme::Usage::None)
                          .with_flex_direction(FlexDirection::Row)
                          .with_align_items(AlignItems::Center)
                          .with_padding(Padding{.left = pixels(6)})
                          .with_debug_name(fmt::format("radio_{}", i)));

    if (row) {
      selected_index = i;
      changed = true;
    }

    // Outer circle ring - visual element centered within touch target
    Color ring_color = is_selected ? ctx.theme.accent : ctx.theme.font_muted;
    auto ring = div(ctx, mk(row.ent(), 0),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(visual_circle_sz),
                                                 pixels(visual_circle_sz)})
                        .with_custom_background(ctx.theme.background)
                        .with_border(ring_color, border_w)
                        .with_rounded_corners(RoundedCorners().all_round())
                        .with_pill()
                        .with_margin(Margin{.right = pixels(10)})
                        .with_skip_tabbing(true)
                        .with_debug_name(fmt::format("radio_ring_{}", i)));

    // Inner filled dot when selected
    if (is_selected) {
      float offset = (visual_circle_sz - dot_sz) / 2.0f;
      div(ctx, mk(ring.ent(), 0),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(dot_sz), pixels(dot_sz)})
              .with_absolute_position()
              .with_translate(offset, offset)
              .with_custom_background(ctx.theme.accent)
              .with_rounded_corners(RoundedCorners().all_round())
              .with_pill()
              .with_skip_tabbing(true)
              .with_debug_name(fmt::format("radio_dot_{}", i)));
    } else {
      // Subtle dash for unselected state (non-color differentiation)
      float dash_w = visual_circle_sz * 0.4f;
      float dash_h = 2.0f;
      float dash_x = (visual_circle_sz - dash_w) / 2.0f;
      float dash_y = (visual_circle_sz - dash_h) / 2.0f;
      div(ctx, mk(ring.ent(), 0),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(dash_w), pixels(dash_h)})
              .with_absolute_position()
              .with_translate(dash_x, dash_y)
              .with_custom_background(ctx.theme.font_muted)
              .with_skip_tabbing(true)
              .with_debug_name(fmt::format("radio_dash_{}", i)));
    }

    // Label - positioned after circle
    auto label_ent =
        div(ctx, mk(row.ent(), 1),
            ComponentConfig{}
                .with_size(ComponentSize{pixels(150), row_size.y_axis})
                .with_label(std::string(labels[i]))
                .with_font(config.font_name, config.font_size)
                .with_custom_text_color(ctx.theme.font)
                .with_skip_tabbing(true)
                .with_debug_name(fmt::format("radio_label_{}", i)));

    // Force left alignment
    if (label_ent.ent().template has<HasLabel>()) {
      label_ent.ent().template get<HasLabel>().set_alignment(
          TextAlignment::Left);
    }
  }

  return {changed, t.ent(), static_cast<int>(selected_index)};
}


/// iOS-style pill toggle switch with sliding knob.
///
/// For a simple circle toggle with check/X indicator, use checkbox()
/// with .with_rounded_corners(RoundedCorners().all_round()).
ElementResult toggle_switch(HasUIContext auto &ctx, EntityParent ep_pair,
                            bool &value,
                            ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  auto label = config.label;
  config.label = "";

  // Ensure toggle row uses Row layout to place label and toggle side-by-side
  if (config.flex_direction == FlexDirection::Column) {
    config.with_flex_direction(FlexDirection::Row);
  }
  config.with_align_items(AlignItems::Center);
  config.with_justify_content(JustifyContent::FlexStart);
  init_component(ctx, ep_pair, config, ComponentType::ToggleSwitch, false,
                 "toggle_switch_row");

  // Add FocusClusterRoot to container for consistent focus ring on entire row
  entity.template addComponentIfMissing<FocusClusterRoot>();

  HasToggleSwitchState &state =
      init_state<HasToggleSwitchState>(entity, [&](auto &) {}, value);
  state.on = value;

  float target = state.on ? 1.0f : 0.0f;
  if (motion::is_instant()) {
    state.animation_progress = target;
  } else {
    const float dt = ctx.dt > 0.f ? ctx.dt : (1.f / 60.f);
    const float factor = 1.f - std::pow(0.8f, dt * 60.f);
    state.animation_progress += (target - state.animation_progress) * factor;
    if (std::fabs(target - state.animation_progress) < 0.001f)
      state.animation_progress = target;
  }

  const Theme &theme = ctx.theme;

  // The caller's switch, or the library's. config.size stays the ROW: an
  // unlabelled switch in a wide row is a common shape, and reading the row
  // as the track would turn every one of those into a 300px pill. The style
  // is where a size means the track.
  const ToggleStyle style = config.toggle_style.value_or(ToggleStyle{});
  const float track_h =
      std::isfinite(style.track_h) ? std::max(8.0f, style.track_h) : 28.0f;
  const float pad = std::isfinite(style.pad)
                        ? std::clamp(style.pad, 0.0f, track_h * 0.5f - 1.0f)
                        : 4.0f;
  // A track narrower than it is tall has nowhere for the knob to go.
  const float track_w =
      std::isfinite(style.track_w) ? std::max(track_h, style.track_w) : 52.0f;
  const float knob_sz = track_h - pad * 2.0f;
  const float travel = track_w - knob_sz - pad * 2.0f;
  // Named from the caller when they named the switch, so a script can tell
  // one setting's track from another's without the app renaming it after
  // the call. The row keeps the name itself.
  const std::string part =
      config.debug_name.empty() ? "toggle" : config.debug_name;

  // The label takes whatever the track leaves. This used to be computed by
  // hand as parent_width - track_w - padding, to dodge expand() resolving
  // wrong; that was grid snapping rounding an expander up past its space, and
  // it is fixed, so let layout do the arithmetic.
  if (!label.empty()) {
    // Reserve the label/track gap up front: expand() fills the remainder, so a
    // fixed right margin shrinks the label by that amount instead of the track.
    div(ctx, mk(entity),
        ComponentConfig::inherit_from(config, part + "_label")
            .with_size(ComponentSize{expand(), config.size.y_axis})
            .with_margin(Margin{.right = pixels(8)})
            .with_label(label)
            .with_color_usage(Theme::Usage::None))
        .ent()
        .template addComponentIfMissing<InFocusCluster>();
  }

  // Pill style (iOS-like sliding knob)
  // knob_sz = track_h - 2*pad ensures the knob circle fits perfectly
  // inside the capsule's rounded ends (centers coincide).

  // Colors — visible gray for OFF, accent for ON
  const Color track_off = style.track_off.value_or(colors::lerp(
      theme.font_muted, colors::lighten(theme.background, 0.3f), 0.4f));
  const Color track_on = style.track_on.value_or(theme.accent);
  const Color track_color =
      colors::lerp(track_off, track_on, state.animation_progress);
  // The knob rides the same progress, so a dark theme's black off knob
  // arrives at white when the knob does rather than when the value flips.
  const Color knob_color = colors::lerp(
      style.knob_off.value_or(Color{255, 255, 255, 255}),
      style.knob_on.value_or(Color{255, 255, 255, 255}),
      state.animation_progress);

  // Track toggle — skip_hover_override keeps correct color on hover
  // Explicit zero padding: a registered Button default would offset the
  // absolute-positioned knob outside the capsule.
  auto track_btn = primitive::toggle_button(
      ctx, mk(entity),
      ComponentConfig::inherit_from(config, part + "_track")
          .with_size(ComponentSize{pixels(track_w), pixels(track_h)})
          .with_padding(Padding{.top = pixels(0),
                                .left = pixels(0),
                                .bottom = pixels(0),
                                .right = pixels(0)})
          .with_custom_background(track_color)
          .with_rounded_corners(RoundedCorners().all_round())
          // A pill is half the track's height. Roundness 0.5 was a quarter
          // of it, so the "iOS-style pill" above drew a 7px corner on a 28px
          // track and the knob's circle never coincided with anything.
          .with_corner_radius(track_h * 0.5f)
          .with_self_align(SelfAlign::Center),
      state.on);
  track_btn.ent().template addComponentIfMissing<InFocusCluster>();
  track_btn.ent().template get<HasColor>().skip_hover_override = true;
  bool clicked = track_btn;

  // Opt-in: the knob's position already carries state.
  if (config.toggle_on_indicator.has_value())
    div(ctx, mk(track_btn.ent(), 10),
        ComponentConfig{}
            .with_debug_name(part + "_on_indicator")
            .with_size(ComponentSize{pixels(track_w / 2.0f - pad),
                                     pixels(track_h - pad * 2.0f)})
            .with_absolute_position()
            .with_translate(pixels(pad + 1.0f), pixels(pad))
            .with_label(config.toggle_on_indicator.value())
            .with_font_size(pixels(track_h * 0.5f))
            .with_custom_text_color(Color{255, 255, 255, 200})
            .with_alignment(TextAlignment::Center)
            .with_skip_tabbing(true));

  if (config.toggle_off_indicator.has_value())
    div(ctx, mk(track_btn.ent(), 11),
        ComponentConfig{}
            .with_debug_name(part + "_off_indicator")
            .with_size(ComponentSize{pixels(track_w / 2.0f - pad),
                                     pixels(track_h - pad * 2.0f)})
            .with_absolute_position()
            .with_translate(pixels(track_w / 2.0f), pixels(pad))
            .with_label(config.toggle_off_indicator.value())
            .with_font_size(pixels(track_h * 12.f / 28.f))
            .with_custom_text_color(Color{255, 255, 255, 160})
            .with_alignment(TextAlignment::Center)
            .with_skip_tabbing(true));

  float knob_x = pad + travel * state.animation_progress;
  div(ctx, mk(track_btn.ent()),
      ComponentConfig{}
          .with_debug_name(part + "_knob")
          .with_size(ComponentSize{pixels(knob_sz), pixels(knob_sz)})
          .with_absolute_position()
          .with_translate(pixels(knob_x), pixels(pad))
          .with_custom_background(knob_color)
          .with_border(style.knob_border.value_or(Color{0, 0, 0, 40}), 1.0f)
          .with_rounded_corners(RoundedCorners().all_round())
          .with_pill()
          .with_skip_tabbing(true));

  // toggle_button already flipped state.on if clicked
  if (clicked) {
    state.changed_since = true;
  }

  detail::apply_accessibility(entity, config, AccessibleRole::Switch, label,
                                state.on ? "on" : "off");
  value = state.on;
  ElementResult result{state.changed_since, entity, value};
  state.changed_since = false;
  return result;
}


} // namespace imm

} // namespace ui

} // namespace afterhours
