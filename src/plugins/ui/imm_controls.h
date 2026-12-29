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

#include "widget_motion.h"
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

  // The label is not a child, so child index cannot order it against one;
  // the shared helper packs the icon left, right or centred instead.
  // Buttons always let the icon drive layout, as they did before.
  config.flex_direction_is_explicit = false;
  detail::add_icon_child(ctx, entity, config, "btn_icon");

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
    if (is_exact_size(max_width.dim) || max_width.dim == Dim::Percent ||
        max_width.dim == Dim::ScreenPercent) {
      // Dividing the number keeps the unit, which is the whole point: a
      // design-width group stays design-width however many buttons it holds.
      config.size.x_axis =
          with_value(max_width, max_width.value / labels.size());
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
            config, config.debug_name_prefix.empty()
                ? fmt::format("checkbox label {}", config.debug_name)
                : config.part_name("checkbox_label"))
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
          config, config.debug_name_prefix.empty()
                ? fmt::format("checkbox indiv from {}", config.debug_name)
                : config.part_name("checkbox_indicator"))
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
       is_exact_size(config.size.y_axis.dim)) &&
      config.size.y_axis.value > 0.f)
    toggle_config.with_size(
        {toggle_config.size.x_axis,
         config.size.y_axis.dim == Dim::Children
             ? pixels(config.size.y_axis.value)
             : config.size.y_axis});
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
  const auto style_mark = [&](HasCheckboxMark *mark) {
    if (!mark)
      return;
    // Written every frame, so dropping the style drops the look with it.
    const auto style = config.checkbox_mark_style.value_or(CheckboxMarkStyle{});
    mark->size_fraction = style.size_fraction;
    mark->thickness = style.thickness;
    mark->color = style.color;
  };
  if (config.widget_motion) {
    // The mark draws itself in over the ~150ms the catalog asks for, and
    // the box crossfades in 120. There was no on/off colour to fade between
    // before -- the box was primary either way -- so the opt-in also gives
    // the unchecked box the surface colour, which is what makes the fade
    // say anything. A styled mark keeps its style through the draw-in.
    const float mark = detail::aim_widget_transform(
        detail::widget_track<float>(indicator, detail::WidgetTrack::CheckboxMark),
        state.on ? 1.f : 0.f, motion::ease(0.15f, motion::ease_out_strong()));
    const bool native = !config.checkbox_checked_indicator.has_value();
    auto *drawn = indicator.template toggleComponent<HasCheckboxMark>(
        native && mark > 0.001f);
    if (drawn)
      drawn->progress = std::clamp(mark, 0.f, 1.f);
    style_mark(drawn);
    indicator.template get<HasLabel>().set_label(
        drawn ? "" : text.value_or(""));
    if (indicator.template has<HasColor>() &&
        indicator.template get<HasColor>().color().a > 0) {
      auto &colour = indicator.template get<HasColor>();
      const Color on_colour = colour.color();
      const Color off_colour = config.disabled
                                   ? ctx.theme.disabled_variant(ctx.theme.surface)
                                   : ctx.theme.surface;
      colour.set(detail::aim_widget_colour(
          detail::widget_track<ColorType>(
              indicator, detail::WidgetTrack::CheckboxBackground),
          state.on ? on_colour : off_colour,
          motion::ease(0.12f, motion::ease_out_strong())));
      // The hover variant would paint over the crossfade.
      colour.skip_hover_override = true;
    }
  } else {
    indicator.template get<HasLabel>().set_label(text.value_or(""));
    auto *drawn = indicator.template toggleComponent<HasCheckboxMark>(
        state.on && !text.has_value());
    if (drawn)
      drawn->progress = 1.f;
    style_mark(drawn);
  }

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

    auto row_config = ComponentConfig::inherit_from(
        config, config.debug_name_prefix.empty()
                    ? fmt::format("checkbox row {}", i)
                    : config.part_name(fmt::format("{}", i)));
    // Each row names its own children under itself, and the group's mark
    // style reaches the rows it exists to style.
    if (!config.debug_name_prefix.empty())
      row_config.with_debug_name_prefix(row_config.debug_name);
    row_config.checkbox_mark_style = config.checkbox_mark_style;
    row_config.checkbox_checked_indicator = config.checkbox_checked_indicator;
    row_config.checkbox_unchecked_indicator =
        config.checkbox_unchecked_indicator;
    if (checkbox(
            ctx, mk(entity, i), value,
            row_config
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
                                    ? config.part_name("radio_tray")
                                    : config.debug_name));

  // Circle dimensions. The row keeps a MIN_TOUCH_TARGET hit area whatever
  // the ring does, because a screen asking for a delicate 14px ring hasn't
  // asked for a delicate target -- and a ring taller than the row grows the
  // row instead of escaping it.
  const RadioStyle style = config.radio_style.value_or(RadioStyle{});
  const float visual_circle_sz = std::max(0.f, style.ring_size);
  const float dot_sz = std::clamp(style.dot_size, 0.f, visual_circle_sz);
  const float border_w = std::max(0.f, style.border_width);
  const float touch_target_sz = std::max(MIN_TOUCH_TARGET, visual_circle_sz);

  for (size_t i = 0; i < N; ++i) {
    bool is_selected = (i == selected_index);

    // Row button - transparent, for click handling
    // Ensure minimum touch target height
    auto row_size = config.size;
    if (is_exact_size(row_size.y_axis.dim) &&
        row_size.y_axis.value < touch_target_sz) {
      row_size.y_axis = with_value(row_size.y_axis, touch_target_sz);
    }
    auto row = button(ctx, mk(t.ent(), 100 + i),
                      ComponentConfig{}
                          .with_size(row_size)
                          .with_label("")
                          .with_color_usage(Theme::Usage::None)
                          .with_flex_direction(FlexDirection::Row)
                          .with_align_items(AlignItems::Center)
                          .with_padding(Padding{.left = pixels(6)})
                          .with_debug_name(config.part_name(fmt::format("radio_{}", i))));

    if (row) {
      selected_index = i;
      changed = true;
    }
    // The row is a wordless button as far as init_component can tell, and
    // the words sit on a label child layout put there. A radio with no
    // name is the one widget a screen reader user can't do anything with,
    // so the row says what it is itself.
    detail::apply_accessibility(row.ent(), ComponentConfig{},
                                AccessibleRole::Radio, labels[i],
                                i == selected_index ? "on" : "off");

    // The ring and marks are painted by the row. Style and motion state
    // live on its parts, so neither needs a child entity.
    Color ring_color = is_selected
        ? style.ring_selected.value_or(ctx.theme.accent)
        : style.ring.value_or(ctx.theme.font_muted);
    auto &parts = row.ent().template addComponentIfMissing<HasWidgetParts>();
    parts.reset(HasWidgetParts::Kind::RadioMark);
    parts.selected = is_selected;
    parts.ring_size = visual_circle_sz;
    parts.dot_size = dot_sz;
    parts.show_dash = style.show_dash;
    parts.track_name = config.part_name(fmt::format("radio_ring_{}", i));
    parts.fill_name = config.part_name(fmt::format("radio_dot_{}", i));
    parts.dash_name = config.part_name(fmt::format("radio_dash_{}", i));
    parts.track = detail::widget_part_style(
        ctx, ComponentConfig{}
                 .with_custom_background(
                     style.ring_background.value_or(ctx.theme.background))
                 .with_border(ring_color, border_w)
                 .with_rounded_corners(RoundedCorners().all_round())
                 .with_pill());
    parts.fill = detail::widget_part_style(
        ctx, ComponentConfig{}
                 .with_custom_background(style.dot.value_or(ctx.theme.accent))
                 .with_rounded_corners(RoundedCorners().all_round())
                 .with_pill());
    parts.dash = detail::widget_part_style(
        ctx, ComponentConfig{}.with_custom_background(
                 style.dash.value_or(ctx.theme.font_muted)));
    if (config.widget_motion) {
      parts.animated_marks = true;
      const float goal = is_selected ? 1.f : 0.f;
      const float scale = detail::aim_widget_transform(
          detail::widget_track<float>(row.ent(), detail::WidgetTrack::RadioScale),
          goal, motion::Spring::press());
      const float fade = detail::aim_widget_fade(
          detail::widget_track<float>(row.ent(), detail::WidgetTrack::RadioFade),
          goal, motion::ease(0.15f, motion::ease_out_strong()));
      parts.dot_scale = std::max(0.f, scale);
      parts.dash_scale = std::clamp(1.f - scale, 0.f, 1.f);
      parts.fill.opacity = fade;
      parts.dash.opacity = 1.f - fade;
    }

    // Label, after the circle. The margin is the ring and the gap it used
    // to take in the row, so the text doesn't move.
    auto label_ent =
        div(ctx, mk(row.ent(), 1),
            ComponentConfig{}
                .with_size(ComponentSize{pixels(std::max(0.f, style.label_width)), row_size.y_axis})
                .with_margin(Margin{.left = pixels(visual_circle_sz + std::max(0.f, style.label_gap))})
                .with_label(std::string(labels[i]))
                .with_font(config.font_name, config.font_size)
                // The caller's text colour was accepted and dropped here.
                .with_custom_text_color(
                    config.custom_text_color.value_or(ctx.theme.font))
                .with_skip_tabbing(true)
                .with_debug_name(config.part_name(fmt::format("radio_label_{}", i))));

    // Force left alignment
    if (label_ent.ent().template has<HasLabel>()) {
      label_ent.ent().template get<HasLabel>().set_alignment(
          TextAlignment::Left);
    }
  }

  detail::apply_accessibility(t.ent(), config, AccessibleRole::Group,
                              config.label);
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
  const bool row_target = config.toggle_row_target;
  if (row_target && config.min_height.dim == Dim::None)
    config.with_min_height(pixels(MIN_TOUCH_TARGET));
  init_component(ctx, ep_pair, config, ComponentType::ToggleSwitch, false,
                 "toggle_switch_row");

  // Add FocusClusterRoot to container for consistent focus ring on entire row
  entity.template addComponentIfMissing<FocusClusterRoot>();

  HasToggleSwitchState &state =
      init_state<HasToggleSwitchState>(entity, [&](auto &) {}, value);
  state.on = value;

  // The label and the empty space beside the track are part of the switch,
  // not decoration near it. The row is only a pointer target -- the track
  // stays the tab stop, so focus order does not gain a second stop.
  bool row_clicked = false;
  if (row_target) {
    entity.template addComponentIfMissing<SkipWhenTabbing>();
    if (auto *listener = entity.template toggleComponent<HasClickListener>(
            !config.disabled, [](Entity &) {})) {
      row_clicked = listener->down;
      if (row_clicked)
        state.on = !state.on;
    }
  }

  float target = state.on ? 1.0f : 0.0f;
  if (motion::is_instant() || (config.widget_motion && motion::is_reduced())) {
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
  // is where a size means the track, in either spelling its accessors accept.
  // An explicit style is in pixels; only the default track in the row-target
  // form sizes itself in h720 units, resolved against the screen height here
  // rather than handed to layout as a screen percent, which would read x
  // against the width and stretch the pill. Dimensions that cannot work
  // still draw a switch, and a knob that doesn't fit shrinks to the track.
  const ToggleStyle style = config.toggle_style.value_or(ToggleStyle{});
  const auto design = [&](float v) {
    return row_target && !config.toggle_style
               ? resolve_to_pixels(h720(v), ctx.screen_height)
               : v;
  };
  const float styled_h = design(style.height());
  const float track_h = std::isfinite(styled_h) ? std::max(8.0f, styled_h) : 28.0f;
  const float styled_pad = design(style.inset());
  const float pad = std::isfinite(styled_pad)
                        ? std::clamp(styled_pad, 0.0f, track_h * 0.5f - 1.0f)
                        : 4.0f;
  // A track narrower than it is tall has nowhere for the knob to go.
  const float styled_w = design(style.width());
  const float track_w =
      std::isfinite(styled_w) ? std::max(track_h, styled_w) : 52.0f;
  const float knob_sz =
      style.knob_size && std::isfinite(*style.knob_size)
          ? std::clamp(design(*style.knob_size), 0.f, track_h)
          : track_h - pad * 2.0f;
  const float travel = std::max(0.f, track_w - knob_sz - pad * 2.0f);
  // An explicit prefix owns the names. Without one, a named switch names
  // its parts from itself, so scripts can tell settings apart.
  const auto toggle_part = [&](std::string_view suffix) {
    if (!config.debug_name_prefix.empty())
      return config.part_name("toggle_" + std::string(suffix));
    return (config.debug_name.empty() ? std::string("toggle") : config.debug_name) +
           "_" + std::string(suffix);
  };

  // The label takes whatever the track leaves. This used to be computed by
  // hand as parent_width - track_w - padding, to dodge expand() resolving
  // wrong; that was grid snapping rounding an expander up past its space, and
  // it is fixed, so let layout do the arithmetic.
  if (!label.empty()) {
    // Reserve the label/track gap up front: expand() fills the remainder, so a
    // fixed right margin shrinks the label by that amount instead of the track.
    div(ctx, mk(entity),
        ComponentConfig::inherit_from(config, toggle_part("label"))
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
  Color track_off = style.track_off.value_or(colors::lerp(
      theme.font_muted, colors::lighten(theme.background, 0.3f), 0.4f));
  Color track_on = style.track_on.value_or(theme.accent);
  Color track_color =
      colors::lerp(track_off, track_on, state.animation_progress);
  // The knob rides the same progress, so a dark theme's black off knob
  // arrives at white when the knob does rather than when the value flips.
  const Color white{255, 255, 255, 255};
  const Color knob_color = colors::lerp(
      style.knob_color(false).value_or(white),
      style.knob_color(true).value_or(white),
      state.animation_progress);
  if (row_target && !config.disabled && ctx.mouse_was_in_subtree(entity.id))
    track_color = colors::lighten(track_color, 0.15f);

  // Track toggle — skip_hover_override keeps correct color on hover
  // Explicit zero padding: a registered Button default would offset the
  // absolute-positioned knob outside the capsule.
  auto track_btn = primitive::toggle_button(
      ctx, mk(entity),
      ComponentConfig::inherit_from(config, toggle_part("track"))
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
  bool clicked = track_btn || row_clicked;

  // Opt-in: the knob's position already carries state.
  if (config.toggle_on_indicator.has_value())
    div(ctx, mk(track_btn.ent(), 10),
        ComponentConfig{}
            .with_debug_name(toggle_part("on_indicator"))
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
            .with_debug_name(toggle_part("off_indicator"))
            .with_size(ComponentSize{pixels(track_w / 2.0f - pad),
                                     pixels(track_h - pad * 2.0f)})
            .with_absolute_position()
            .with_translate(pixels(track_w / 2.0f), pixels(pad))
            .with_label(config.toggle_off_indicator.value())
            .with_font_size(pixels(track_h * 12.f / 28.f))
            .with_custom_text_color(Color{255, 255, 255, 160})
            .with_alignment(TextAlignment::Center)
            .with_skip_tabbing(true));

  // Indicators keep the knob an entity below, because text children
  // paint after their owner. Otherwise the track paints it.
  // Knob, a white circle with a subtle dark border. Held down, an animated
  // knob widens towards the middle of the track: the outer edge stays where
  // it was, so the knob reads as stretching rather than sliding. The
  // widening can't pass the travel a tight styled track actually has.
  float knob_w = knob_sz;
  if (config.widget_motion) {
    const bool pressed = !config.disabled &&
                         ctx.contains_in_subtree(entity.id, ctx.prev_active_id);
    knob_w = detail::aim_widget_transform(
        detail::widget_track<float>(track_btn.ent(),
                                    detail::WidgetTrack::ToggleKnobWidth),
        knob_sz + (pressed ? design(4.0f) : 0.f), motion::Spring::press());
    knob_w = std::clamp(knob_w, knob_sz * 0.5f, knob_sz + travel);
  }
  float knob_x = pad + travel * state.animation_progress -
                 (knob_w - knob_sz) * state.animation_progress;
  const float knob_y = (track_h - knob_sz) / 2.0f;
  const auto knob_config =
      ComponentConfig{}
          .with_debug_name(toggle_part("knob"))
          .with_size(ComponentSize{pixels(knob_w), pixels(knob_sz)})
          .with_absolute_position()
          .with_translate(pixels(knob_x), pixels(knob_y))
          .with_custom_background(knob_color)
          .with_border(style.knob_border.value_or(Color{0, 0, 0, 40}), 1.0f)
          .with_rounded_corners(RoundedCorners().all_round())
          .with_pill()
          .with_skip_tabbing(true);
  if (config.toggle_on_indicator.has_value() ||
      config.toggle_off_indicator.has_value()) {
    track_btn.ent().template removeComponentIfExists<HasWidgetParts>();
    div(ctx, mk(track_btn.ent()), knob_config);
  } else {
    auto &parts =
        track_btn.ent().template addComponentIfMissing<HasWidgetParts>();
    parts.reset(HasWidgetParts::Kind::ToggleKnob);
    parts.value = state.animation_progress;
    parts.handle_rect = RectangleType{knob_x, knob_y, knob_w, knob_sz};
    parts.handle_name = toggle_part("knob");
    parts.handle = detail::widget_part_style(ctx, knob_config);
  }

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
