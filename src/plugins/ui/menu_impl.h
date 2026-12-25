#pragma once


#include "menu.h"

namespace afterhours::ui::imm {

namespace detail {

AH_DEF bool dismiss_menu(UIContextCore &ctx, UIActionPort actions,
                         HasMenuState &state, bool open) {
  if (!state.was_open_last_frame)
    return !open;
  const bool inside = ctx.focus_in_subtree(state.panel);
  const bool outside_press =
      ctx.mouse.just_pressed &&
      !is_point_inside_entity_tree(state.panel, ctx.mouse.pos);
  // Only inside, open last frame.
  const bool escape = inside && actions.pressed(UIAction::MenuBack);
  if (open && inside && !escape && !outside_press)
    return false;
  if (inside)
    ctx.restore_focus(state.restore_focus);
  state.was_open_last_frame = false;
  auto panel = UICollectionHolder::getEntityForID(state.panel);
  if (panel.valid())
    panel.asE().template addComponentIfMissing<ShouldHide>();
  return true;
}

}

AH_DEF int menu_list(UIContextCore &ctx, UIActionPort actions,
                     EntityParent ep_pair, detail::ItemList<MenuItem> items,
                     const RectangleType &anchor, bool &open,
                     overlay::Placement preferred, ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);
  auto &state = entity.template addComponentIfMissing<HasMenuState>();

  // Holder built closed: needs rect.
  ComponentConfig root_config =
      ComponentConfig::inherit_from(config, "menu_root")
          .with_size(ComponentSize{pixels(0.f), pixels(0.f)})
          .without_border()
          .with_skip_tabbing(true);
  init_component(ctx, ep_pair, root_config, ComponentType::Div, false,
                 "menu_root");

  if (!open || items.empty()) {
    detail::dismiss_menu(ctx, actions, state, false);
    open = false;
    state.was_open_last_frame = false;
    return kNoMenuSelection;
  }

  const float item_h = config.size.y_axis.value > 0.f
                           ? config.size.y_axis.value
                           : default_component_size.y;
  const float width =
      config.size.x_axis.value > 0.f ? config.size.x_axis.value : anchor.width;

  float total_h = 0.f;
  size_t longest_shortcut = 0;
  bool any_marks = false;
  for (size_t i = 0; i < items.size(); i++) {
    const MenuItem &it = items[i];
    total_h += it.separator ? item_h * 0.25f : item_h;
    longest_shortcut = std::max(longest_shortcut, it.shortcut.size());
    any_marks = any_marks || it.mark != MenuMark::None;
  }
  const float mark_col = any_marks ? item_h : 0.f;

  const float room = std::max(
      overlay::detail::room_for(overlay::Placement::Below, anchor,
                                ctx.screen_width, ctx.screen_height, 0.f),
      overlay::detail::room_for(overlay::Placement::Above, anchor,
                                ctx.screen_width, ctx.screen_height, 0.f));
  const float bounded_h = std::min(total_h, std::max(item_h, room));
  const bool bounded = bounded_h < total_h;

  // Glyph ~half row; half menu ceiling.
  const float shortcut_pad = item_h * 0.25f;
  const float gutter =
      longest_shortcut == 0
          ? 0.f
          : std::min(width * 0.5f,
                     static_cast<float>(longest_shortcut) * item_h * 0.3f +
                         shortcut_pad * 2.f);

  const auto placed = overlay::place(anchor, width, bounded_h, ctx.screen_width,
                                     ctx.screen_height, preferred);

  // Relative to menu_root, not its parent.
  const RectangleType root_rect = entity.template get<UIComponent>().rect();
  const float local_x = placed.x - root_rect.x;
  const float local_y = placed.y - root_rect.y;

  // Square panel; inset past border.
  const float bw = config.border_config.has_value()
                       ? config.border_config->top.thickness.value
                       : 0.f;

  auto list_config =
      ComponentConfig::inherit_from(config, "menu_list")
          .with_background(Theme::Usage::Surface)
          .disable_rounded_corners()
          .with_padding(Padding::all(pixels(bw)))
          .with_size(ComponentSize{pixels(width), bounded ? pixels(bounded_h)
                                                          : children(item_h)})
          .with_flex_direction(FlexDirection::Column)
          .with_no_wrap()
          .with_absolute_position(local_x, local_y)
          .with_render_layer(config.render_layer + overlay::OVERLAY_BASE);
  if (bounded)
    list_config.with_overflow(Overflow::Scroll, Axis::Y);
  auto list = tray(ctx, mk(entity), list_config);
  if (list.ent().template has<HasColor>())
    list.ent().template get<HasColor>().skip_hover_override = true;

  Size row_pad_left = spacing_to_size(Spacing::sm);
  Size row_pad_top = spacing_to_size(Spacing::sm);
  if (const auto *def = UIStylingDefaults::get().find_component_config(
          ComponentType::Button)) {
    if (def->padding.left.dim != Dim::None)
      row_pad_left = def->padding.left;
    if (def->padding.top.dim != Dim::None)
      row_pad_top = def->padding.top;
  }
  if (!config.padding_is_default) {
    if (config.padding.left.dim != Dim::None)
      row_pad_left = config.padding.left;
    if (config.padding.top.dim != Dim::None)
      row_pad_top = config.padding.top;
  }
  const auto scaling =
      ctx.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode);
  const float row_pad =
      resolve_to_pixels(row_pad_left, ctx.screen_height, scaling,
                        ctx.theme.ui_scale, ctx.screen_height);
  const float row_pad_y =
      resolve_to_pixels(row_pad_top, ctx.screen_height, scaling,
                        ctx.theme.ui_scale, ctx.screen_height);

  int chosen = kNoMenuSelection;
  int index = 0;
  for (size_t item_index = 0; item_index < items.size(); item_index++) {
    const MenuItem &item = items[item_index];
    if (item.separator) {
      // Transparent band is divider.
      div(ctx, mk(list.ent(), index),
          ComponentConfig::inherit_from(config, "menu_separator")
              .with_size(ComponentSize{percent(1.0f), pixels(item_h * 0.25f)})
              .disable_rounded_corners()
              .without_border()
              .with_transparent_bg()
              .with_skip_tabbing(true));
      index++;
      continue;
    }

    // Square rows: no notches.
    auto row = ComponentConfig::inherit_from(config,
                                             fmt::format("menu_item_{}", index))
                   .with_size(ComponentSize{percent(1.0f), pixels(item_h)})
                   .disable_rounded_corners()
                   .without_border()
                   .with_label(item.label)
                   .with_disabled(item.disabled);
    const bool caller_set_padding = config.padding_explicitly_set ||
                                    config.padding.top.dim != Dim::None ||
                                    config.padding.left.dim != Dim::None ||
                                    config.padding.bottom.dim != Dim::None ||
                                    config.padding.right.dim != Dim::None;
    if (!config.padding_is_default && caller_set_padding)
      row.with_padding(config.padding);
    if (config.color_usage != Theme::Usage::Default &&
        config.color_usage != Theme::Usage::Custom)
      row.with_background(config.color_usage);
    if (config.hover_color.has_value())
      row.with_custom_hover_bg(*config.hover_color);
    if (config.text_color_usage != Theme::Usage::Default &&
        config.text_color_usage != Theme::Usage::Custom)
      row.with_text_color(config.text_color_usage);
    // Centred labels hit gutter.
    if (gutter > 0.f || any_marks)
      row.with_alignment(TextAlignment::Left);
    if (any_marks)
      row.with_text_inset(mark_col, 0.f);
    else if (row.label_alignment == TextAlignment::Left)
      row.with_text_inset(row_pad / ctx.theme.ui_scale, 0.f);
    if (item.disabled) {
      // Disabled fill near-transparent.
      const Color fill =
          colors::lighten(ctx.theme.from_usage(Theme::Usage::Surface), 0.06f);
      row.with_custom_background(colors::transparent())
          .with_on_draw_bg(
              [fill](RectangleType r) { afterhours::draw_rectangle(r, fill); });
    }

    auto item_el = button(ctx, mk(list.ent(), index), row);
    if (item_el && !item.disabled)
      chosen = index;

    // Row children: no double-count height.
    if (!item.shortcut.empty()) {
      const bool highlighted =
          !item.disabled && (ctx.mouse_was_in_subtree(item_el.ent().id) ||
                             ctx.visual_focus_id == item_el.ent().id);
      div(ctx, mk(item_el.ent(), 1),
          ComponentConfig::inherit_from(config, "menu_shortcut")
              .with_size(
                  ComponentSize{pixels(gutter - shortcut_pad), pixels(item_h)})
              .without_border()
              .with_transparent_bg()
              .with_absolute_position(width - gutter - bw - row_pad, -row_pad_y)
              .with_label(item.shortcut)
              .with_alignment(TextAlignment::Right)
              .with_custom_text_color(
                  highlighted ? ctx.theme.from_usage(Theme::Usage::Font)
                  : config.custom_text_color.has_value()
                      ? *config.custom_text_color
                  : config.text_color_usage != Theme::Usage::Default
                      ? ctx.theme.from_usage(config.text_color_usage)
                      : ctx.theme.from_usage(Theme::Usage::FontMuted))
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_render_layer(config.render_layer + overlay::OVERLAY_BASE +
                                 1));
    }
    if (item.checked && item.mark != MenuMark::None) {
      const Color mark_color = ctx.theme.from_usage(
          item.disabled ? Theme::Usage::FontMuted : Theme::Usage::Font);
      const MenuMark mark = item.mark;
      div(ctx, mk(item_el.ent(), 2),
          ComponentConfig::inherit_from(config,
                                        fmt::format("menu_mark_{}", index))
              .with_size(ComponentSize{pixels(item_h), pixels(item_h)})
              .with_absolute_position(-row_pad, -row_pad_y)
              .without_border()
              .with_transparent_bg()
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_render_layer(config.render_layer + overlay::OVERLAY_BASE +
                                 1)
              .with_on_draw_fg([mark, mark_color](RectangleType r) {
                const float size = std::min(r.width, r.height) * 0.5f;
                const float x = r.x + (r.width - size) * 0.5f;
                const float y = r.y + (r.height - size) * 0.5f;
                if (mark == MenuMark::Check) {
                  afterhours::draw_line_ex({x + size * 0.20f, y + size * 0.50f},
                                           {x + size * 0.43f, y + size * 0.73f},
                                           size / 11.f, mark_color);
                  afterhours::draw_line_ex({x + size * 0.43f, y + size * 0.73f},
                                           {x + size * 0.82f, y + size * 0.25f},
                                           size / 11.f, mark_color);
                } else {
                  afterhours::draw_circle_v(
                      {r.x + r.width * 0.5f, r.y + r.height * 0.5f},
                      size * 0.22f, mark_color);
                }
              }));
    }
    index++;
  }

  state.panel = list.ent().id;
  if (!state.was_open_last_frame) {
    state.restore_focus = ctx.capture_focus();
    ctx.set_focus(state.panel);
  }
  if (chosen != kNoMenuSelection)
    open = false;
  if (detail::dismiss_menu(ctx, actions, state, open))
    open = false;
  state.was_open_last_frame = open;

  return chosen;
}

AH_DEF int dropdown_menu(UIContextCore &ctx, UIActionPort actions,
                         EntityParent ep_pair, const std::string &label,
                         detail::ItemList<MenuItem> items, bool &open,
                         ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);

  // Caller config: inherit drops position.
  ComponentConfig holder = config;
  holder.with_debug_name("dropdown_menu");
  init_component(ctx, ep_pair, holder, ComponentType::Div, false,
                 "dropdown_menu");

  // Square trigger: menu seam.
  if (button(ctx, mk(entity, 0),
             ComponentConfig::inherit_from(config, "dropdown_menu_trigger")
                 .with_size(ComponentSize{percent(1.0f), config.size.y_axis})
                 .disable_rounded_corners()
                 .with_label(label)))
    open = !open;

  const RectangleType anchor = entity.template get<UIComponent>().rect();
  return menu_list(ctx, actions, mk(entity, 1), items, anchor, open,
                   overlay::Placement::Below, config);
}

AH_DEF int context_menu(UIContextCore &ctx, UIActionPort actions,
                        EntityParent ep_pair, detail::ItemList<MenuItem> items,
                        const Vector2Type &at, bool &open,
                        ComponentConfig config) {
  const RectangleType anchor{at.x, at.y, 0.f, 0.f};
  return menu_list(ctx, actions, ep_pair, items, anchor, open,
                   overlay::Placement::Below, config);
}

AH_DEF ElementResult popover(UIContextCore &ctx, UIActionPort actions,
                             EntityParent ep_pair, const RectangleType &anchor,
                             bool &open, overlay::Placement preferred,
                             ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);

  // Built closed: holder needs rect.
  ComponentConfig root_config =
      ComponentConfig::inherit_from(config, "popover_root")
          .with_size(ComponentSize{pixels(0.f), pixels(0.f)})
          .without_border()
          .with_skip_tabbing(true);
  init_component(ctx, ep_pair, root_config, ComponentType::Div, false,
                 "popover_root");

  const bool was_open = entity.template has<HasMenuState>() &&
                        entity.template get<HasMenuState>().was_open_last_frame;
  if (!open && !was_open)
    return ElementResult{false, entity};
  auto &state = entity.template addComponentIfMissing<HasMenuState>();

  const bool dismissed = detail::dismiss_menu(ctx, actions, state, open);
  const bool final_frame = dismissed && open && was_open;
  if (dismissed && !final_frame) {
    open = false;
    return ElementResult{false, entity};
  }
  if (final_frame)
    open = false;

  const float width =
      config.size.x_axis.value > 0.f ? config.size.x_axis.value : anchor.width;
  const float height = config.size.y_axis.value > 0.f
                           ? config.size.y_axis.value
                           : default_component_size.y;

  const auto placed = overlay::place(anchor, width, height, ctx.screen_width,
                                     ctx.screen_height, preferred);

  // Against popover_root itself.
  const RectangleType root_rect = entity.template get<UIComponent>().rect();

  auto panel =
      tray(ctx, mk(entity),
           ComponentConfig::inherit_from(config, config.debug_name.empty()
                                                     ? "popover_panel"
                                                     : config.debug_name)
               .with_background(Theme::Usage::Surface)
               .with_size(ComponentSize{pixels(width), pixels(height)})
               .with_flex_direction(FlexDirection::Column)
               .with_absolute_position(placed.x - root_rect.x,
                                       placed.y - root_rect.y)
               .with_render_layer(config.render_layer + overlay::OVERLAY_BASE));
  if (panel.ent().template has<HasColor>())
    panel.ent().template get<HasColor>().skip_hover_override = true;

  state.panel = panel.ent().id;
  if (!was_open) {
    state.restore_focus = ctx.capture_focus();
    ctx.set_focus(state.panel);
  }
  state.was_open_last_frame = open;

  return ElementResult{true, panel.ent()};
}

}
