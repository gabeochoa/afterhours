#pragma once

// Layout widgets: stacks, dividers, split panes, tray, alert, separator
// and icon rows. Included by imm_layout.h in header-only mode, and by
// src/lib/ui_imm_layout.cpp in compiled mode. See docs/compiled_mode.md.
//
// vsplit and hsplit stayed templates in the header. N is the
// structured-binding return type, and what is left of them is a div per
// region through the compiled div.

#include "imm_layout.h"

namespace afterhours {

namespace ui {

namespace imm {

AH_DEF ElementResult hstack(UIContextCore &ctx, EntityParent ep_pair,
                            ComponentConfig config) {
  config.with_flex_direction(FlexDirection::Row);
  if (config.size.is_default) {
    config.with_size(ComponentSize{percent(1.0f), children()});
  }
  return div(ctx, ep_pair, config);
}

AH_DEF ElementResult vstack(UIContextCore &ctx, EntityParent ep_pair,
                            ComponentConfig config) {
  config.with_flex_direction(FlexDirection::Column);
  if (config.size.is_default) {
    config.with_size(ComponentSize{percent(1.0f), children()});
  }
  return div(ctx, ep_pair, config);
}

AH_DEF ElementResult divider(UIContextCore &ctx, EntityParent ep_pair,
                             Axis axis, ComponentConfig config) {
  constexpr float default_thickness = 4.f;
  const bool moves_in_x = (axis == Axis::X);

  if (config.size.is_default)
    config.with_size(
        moves_in_x ? ComponentSize{pixels(default_thickness), percent(1.f)}
                   : ComponentSize{percent(1.f), pixels(default_thickness)});
  config.with_cursor(moves_in_x ? CursorType::ResizeH : CursorType::ResizeV);

  auto elem = div(ctx, ep_pair, config);
  Entity &entity = elem.ent();
  const Size across = moves_in_x ? config.size.x_axis : config.size.y_axis;
  const float min_hit = ctx.theme.divider_min_hit_thickness;
  if (across.dim == Dim::Pixels && across.value < min_hit) {
    const float pad = (min_hit - across.value) / 2.f;
    HasHitExpand &expand = entity.addComponentIfMissing<HasHitExpand>();
    expand.pad_x = moves_in_x ? pad : 0.f;
    expand.pad_y = moves_in_x ? 0.f : pad;
  }
  // The no-op callback is only there to make the element hit-testable; the
  // movement is read off `down` on the next build pass instead, so the caller
  // can act on it in normal control flow rather than inside a lambda.
  entity.addComponentIfMissing<HasDragListener>([](Entity &) {});

  const float moved = entity.get<HasDragListener>().down
                          ? (moves_in_x ? ctx.mouse.delta.x : ctx.mouse.delta.y)
                          : 0.f;
  return ElementResult{moved != 0.f, entity, moved};
}

AH_DEF ElementResult divider_line(UIContextCore &ctx, EntityParent ep_pair,
                                  Axis axis, ComponentConfig config) {
  const bool horizontal = (axis == Axis::X);
  if (config.size.is_default)
    config.with_size(horizontal ? ComponentSize{percent(1.f), pixels(1.f)}
                                : ComponentSize{pixels(1.f), percent(1.f)});
  if (config.color_usage == Theme::Usage::Default &&
      !config.custom_color.has_value())
    config.with_custom_background(ctx.theme.subtle_border());
  return div(ctx, ep_pair, config);
}

AH_DEF ElementResult value_pill(UIContextCore &ctx, EntityParent ep_pair,
                                const std::string &text,
                                ComponentConfig config) {
  if (!text.empty())
    config.with_label(text);
  if (config.label_alignment == TextAlignment::None)
    config.with_alignment(TextAlignment::Center);
  if (config.size.is_default)
    config.with_size(ComponentSize{children(), pixels(28.f)});
  if (!config.has_padding() && !config.padding_explicitly_set)
    config.with_padding(Padding::horizontal(pixels(12.f)));
  if (!config.corner_radius.has_value())
    config.with_roundness(1.f);
  if (config.color_usage == Theme::Usage::Default &&
      !config.custom_color.has_value())
    config.with_color_usage(Theme::Usage::Surface);
  config.with_align_items(AlignItems::Center)
      .with_justify_content(JustifyContent::Center);
  return div(ctx, ep_pair, config);
}

AH_DEF ElementResult settings_list(UIContextCore &ctx, EntityParent ep_pair,
                                   ComponentConfig config) {
  config.flex_direction = FlexDirection::Column;
  if (config.size.is_default)
    config.with_size(ComponentSize{percent(1.f), children()});
  return div(ctx, ep_pair, config);
}

AH_DEF ElementResult settings_row(UIContextCore &ctx, EntityParent ep_pair,
                                  const std::string &label,
                                  ComponentConfig config) {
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

} // namespace imm

} // namespace ui

} // namespace afterhours

namespace afterhours {

namespace ui {

namespace imm {

namespace detail {

AH_DEF std::array<ElementResult, 3>
split_pane_impl(UIContextCore &ctx, EntityParent ep_pair, FlexDirection dir,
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

  auto first = div(ctx, mk(container.ent(), 0),
                   ComponentConfig{}.with_size(region_size(percent(ratio))));
  auto bar = divider(ctx, mk(container.ent(), 1), row ? Axis::X : Axis::Y);
  auto second = div(ctx, mk(container.ent(), 2),
                    ComponentConfig{}.with_size(region_size(expand(1.f))));

  // The container's rect is last frame's, which is all there is during the
  // build pass and is zero on the very first frame. Resize the first region in
  // place rather than waiting for the next frame, so the bar tracks the cursor.
  const Rectangle box = container.cmp().rect();
  const float extent = row ? box.width : box.height;
  if (bar && extent > 0.f) {
    // Clamped here rather than by the caller after the fact: the in place
    // resize below uses this value, so a caller clamping afterwards left the
    // layout showing the overshoot and the bar bounced every frame of a drag
    // past its limit.
    ratio = std::clamp(ratio + (bar.template as<float>() / extent), min_ratio,
                       max_ratio);
    UIComponent &cmp = first.cmp();
    if (row)
      cmp.set_desired_width(percent(ratio));
    else
      cmp.set_desired_height(percent(ratio));
  }

  return {first, bar, second};
}

} // namespace detail

} // namespace imm

} // namespace ui

} // namespace afterhours

namespace afterhours {

namespace ui {

namespace imm {

AH_DEF std::array<ElementResult, 3>
hsplit_pane(UIContextCore &ctx, EntityParent ep_pair, float &ratio,
            ComponentConfig config, float min_ratio, float max_ratio) {
  return detail::split_pane_impl(ctx, ep_pair, FlexDirection::Row, ratio,
                                 std::move(config), min_ratio, max_ratio);
}

AH_DEF std::array<ElementResult, 3>
vsplit_pane(UIContextCore &ctx, EntityParent ep_pair, float &ratio,
            ComponentConfig config, float min_ratio, float max_ratio) {
  return detail::split_pane_impl(ctx, ep_pair, FlexDirection::Column, ratio,
                                 std::move(config), min_ratio, max_ratio);
}

AH_DEF ElementResult spacer(UIContextCore &ctx, EntityParent ep_pair,
                            ComponentConfig config) {
  if (config.size.is_default) {
    config.with_size(ComponentSize{expand(), expand()});
  }
  config.with_color_usage(Theme::Usage::None).with_skip_tabbing(true);
  return div(ctx, ep_pair, config);
}

AH_DEF ElementResult tray(UIContextCore &ctx, EntityParent ep_pair,
                          ComponentConfig config) {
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

AH_DEF ElementResult alert(UIContextCore &ctx, EntityParent ep_pair,
                           std::string_view message, ComponentConfig config,
                           AlertLevel level, bool dismissible) {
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
      HAS_TITLE ? fmt::format("{} {}", TITLE, message) : std::string(message));
  config
      .with_accessible(AccessibleRole::Text,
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
          .with_size(ComponentSize{DefaultSpacing::resolve(28.f),
                                   DefaultSpacing::resolve(28.f)})
          .with_custom_background(LEVEL_COLOR)
          .with_custom_text_color(colors::auto_text_color(
              LEVEL_COLOR, ctx.theme.font, ctx.theme.darkfont))
          .with_auto_text_color(false)
          .with_roundness(1.f)
          .with_alignment(TextAlignment::Center)
          .with_align_items(AlignItems::Center)
          .with_justify_content(JustifyContent::Center)
          .with_debug_name("alert_icon")
          .with_ignore_pointer_events());

  auto text_column = div(ctx, mk(entity, 1),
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
                .with_size(ComponentSize{DefaultSpacing::resolve(32.f),
                                         DefaultSpacing::resolve(32.f)})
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

AH_DEF ElementResult separator(UIContextCore &ctx, EntityParent ep_pair,
                               SeparatorOrientation orientation,
                               ComponentConfig config) {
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

AH_DEF ElementResult
icon_row(UIContextCore &ctx, EntityParent ep_pair,
         afterhours::texture_manager::Texture spritesheet,
         detail::ItemList<afterhours::texture_manager::Rectangle> frames,
         float scale, ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);

  if (config.debug_name.empty())
    config.with_debug_name("icon_row");
  auto row = hstack(ctx, ep_pair, config);

  for (size_t i = 0; i < frames.size(); i++) {
    const auto &frame = frames[i];
    auto icon_width = pixels(frame.width * scale);
    auto icon_height = pixels(frame.height * scale);

    sprite(ctx, mk(row.ent(), static_cast<int>(i)), spritesheet, frame,
           ComponentConfig::inherit_from(config)
               .with_image_alignment(
                   afterhours::texture_manager::HasTexture::Alignment::Center)
               .with_size(ComponentSize{icon_width, icon_height})
               .with_skip_grid_snap(config.skip_grid_snap)
               .with_debug_name(fmt::format("icon_row_item_{}", i)));
  }

  return {false, row.ent()};
}

} // namespace imm

} // namespace ui

} // namespace afterhours
