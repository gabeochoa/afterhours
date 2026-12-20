#pragma once

// Colour swatches: preset panels, the popover editor and its surfaces.
// Included by color_swatch.h in header-only mode, and by
// src/lib/ui_color_swatch.cpp in compiled mode. See docs/compiled_mode.md.
//
// Arrow keys and popover dismissal go through the action port. The hex
// field does not: it is a text_input, so it stays typed in the header and
// arrives here as one function pointer. The draw helpers and layout
// arithmetic stayed inline, where the draw callbacks use them.

#include "color_swatch.h"

namespace afterhours {

namespace ui {

namespace imm {

namespace color_swatch_detail {

AH_DEF float row_height(UIContextCore &ctx, const ComponentConfig &config) {
  const float px = resolve_to_pixels(config.size.y_axis, ctx.screen_width,
                                     ctx.screen_height);
  // Fall back only when the height did not resolve; a small positive
  // height is the caller's choice and passes through.
  return std::max(px, 28.f * static_cast<float>(px <= 0.f));
}

AH_DEF float button_pad(UIContextCore &ctx, Axis axis) {
  Size pad = spacing_to_size(Spacing::sm);
  if (const auto *defaults = UIStylingDefaults::get().find_component_config(
          ComponentType::Button)) {
    const Size side =
        axis == Axis::X ? defaults->padding.left : defaults->padding.top;
    if (side.dim != Dim::None)
      pad = side;
  }
  return resolve_to_pixels(
      pad, ctx.screen_height,
      ctx.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode),
      ctx.theme.ui_scale, ctx.screen_height);
}

AH_DEF bool channel_row(UIContextCore &ctx, EntityParent row_pair,
                        const std::string &name, const std::string &letter,
                        const std::string &readout, float &channel01,
                        const ComponentConfig &config, float item_h) {
  auto row = div(ctx, row_pair,
                 ComponentConfig::inherit_from(config, "color_channel_row")
                     .with_size(ComponentSize{percent(1.f), pixels(item_h)})
                     .with_flex_direction(FlexDirection::Row)
                     .with_align_items(AlignItems::Center)
                     .with_transparent_bg()
                     .without_border());
  div(ctx, mk(row.ent(), 0),
      ComponentConfig::inherit_from(config, "color_channel_label")
          .with_size(ComponentSize{percent(0.07f), pixels(item_h)})
          .with_label(letter)
          .with_transparent_bg()
          .without_border()
          .with_skip_tabbing(true));
  // Percent widths across the row, not expand() for the slider: a slider
  // handle is a percent of its track, and a percent under an expand()-sized
  // ancestor is left at zero, which would take the handle with it.
  const bool changed = static_cast<bool>(
      slider(ctx, mk(row.ent(), 1), channel01,
             ComponentConfig::inherit_from(config, name)
                 .with_size(ComponentSize{percent(0.78f), pixels(item_h)})));
  div(ctx, mk(row.ent(), 2),
      ComponentConfig::inherit_from(config, "color_channel_value")
          .with_size(ComponentSize{percent(0.15f), pixels(item_h)})
          .with_label(readout)
          .with_alignment(TextAlignment::Right)
          .with_transparent_bg()
          .without_border()
          .with_skip_tabbing(true));
  return changed;
}

AH_DEF bool popover_toggle(UIContextCore &ctx, HasColorSwatchState &state,
                           const RectangleType &anchor, bool clicked, bool open,
                           bool disabled) {
  if (ctx.mouse.just_pressed && open && is_mouse_inside(ctx.mouse.pos, anchor))
    state.press_began_while_open = true;
  const bool toggle = clicked && !disabled && !state.press_began_while_open;
  if (ctx.mouse.just_released)
    state.press_began_while_open = false;
  return toggle;
}

AH_DEF bool preset_panel(UIContextCore &ctx, HexField hex,
                         EntityParent body_pair, HasColorSwatchState &state,
                         Color &value, std::span<const Color> presets,
                         const PresetLayout &layout,
                         const ComponentConfig &config, float item_h,
                         bool full_width, bool &picked) {
  picked = false;
  // Recomputed from last frame's hot chip below. The anchor was already
  // built from the previous value this frame, so a preview shows one
  // frame after the pointer lands, the same lag was_hot has everywhere.
  state.hover_preview.reset();
  // The popover already sized its panel from this layout, so the body
  // there fills it; a standalone grid takes the caller's axis instead.
  auto body_config = ComponentConfig::inherit_from(config, "color_preset_panel")
                         .with_padding(Padding::all(pixels(layout.pad)))
                         .with_gap(pixels(layout.gap))
                         .with_transparent_bg()
                         .without_border();
  body_config.with_size(
      full_width ? ComponentSize{percent(1.f), percent(1.f)}
                 : ComponentSize{config.size.x_axis, children(item_h)});
  auto body = vstack(ctx, body_pair, body_config);

  const Color focus_color = ctx.theme.from_usage(Theme::Usage::Focus);
  bool changed = false;
  for (int row_i = 0; row_i < layout.rows; row_i++) {
    auto row =
        div(ctx, mk(body.ent(), row_i),
            ComponentConfig::inherit_from(config, "color_presets_row")
                .with_size(ComponentSize{percent(1.f), pixels(layout.chip_h)})
                .with_flex_direction(FlexDirection::Row)
                .with_gap(pixels(layout.gap))
                .with_transparent_bg()
                .without_border()
                .with_skip_tabbing(true));
    for (int col = 0; col < layout.columns; col++) {
      const size_t idx = static_cast<size_t>(row_i * layout.columns + col);
      if (idx >= presets.size())
        break;
      const Color preset = presets[idx];
      auto chip = ComponentConfig::inherit_from(
                      config, fmt::format("color_preset_{}", idx))
                      .with_size(ComponentSize{pixels(layout.chip_w),
                                               pixels(layout.chip_h)})
                      .with_custom_background(preset)
                      .with_custom_hover_bg(colors::lighten(preset, 0.3f))
                      .with_corner_radius(4.f)
                      .with_tooltip(
                          "#" + colors::to_hex_string(preset, preset.a < 255));
      if (same_color(preset, value))
        chip.with_border(focus_color, std::max(1.f, item_h * 0.06f));
      if (preset.a < 255) {
        const Color dark = ctx.theme.from_usage(Theme::Usage::Background);
        const Color light = ctx.theme.from_usage(Theme::Usage::Surface);
        chip.with_on_draw_bg(
            [dark, light](RectangleType r) { draw_checker(r, dark, light); });
      }
      auto chip_result = button(ctx, mk(row.ent(), col), chip);
      if (ctx.was_hot(chip_result.id()))
        state.hover_preview = preset;
      if (chip_result) {
        if (!same_color(preset, value))
          changed = true;
        value = preset;
        picked = true;
        state.hover_preview.reset();
      }
    }
  }
  changed =
      hex.build(mk(body.ent(), layout.rows), state, value, config, item_h) ||
      changed;
  return changed;
}

AH_DEF void apply_editor_pos(HasColorSwatchState &state, EditorSurface kind,
                             float nx, float ny) {
  colors::HSV hsv = colors::to_hsv(state.editor_value);
  const unsigned char alpha = state.editor_value.a;
  switch (kind) {
  case EditorSurface::SV:
    hsv.s = std::clamp(nx, 0.f, 1.f);
    hsv.v = 1.f - std::clamp(ny, 0.f, 1.f);
    set_editor_pending(state, colors::from_hsv(hsv, alpha));
    return;
  case EditorSurface::Hue:
    hsv.h = std::clamp(nx, 0.f, 1.f) * 360.f;
    set_editor_pending(state, colors::from_hsv(hsv, alpha));
    return;
  case EditorSurface::Alpha: {
    Color next = state.editor_value;
    next.a = static_cast<unsigned char>(
        std::round(std::clamp(nx, 0.f, 1.f) * 255.f));
    set_editor_pending(state, next);
    return;
  }
  }
}

AH_DEF void attach_editor_surface(Entity &ent, EntityID state_id,
                                  EditorSurface kind) {
  ent.addComponentIfMissing<HasDragListener>([](Entity &) {}).cb =
      [state_id, kind](Entity &e) {
        HasColorSwatchState *state = editor_state(state_id);
        if (!state || !e.template has<UIComponent>())
          return;
        const RectangleType r = e.template get<UIComponent>().rect();
        if (r.width <= 0.f || r.height <= 0.f)
          return;
        const auto mp = input::get_mouse_position();
        apply_editor_pos(*state, kind, (mp.x - r.x) / r.width,
                         (mp.y - r.y) / r.height);
      };
  ent.addComponentIfMissing<HasLeftRightListener>([](Entity &, int) {}).cb =
      [state_id, kind](Entity &, int dir) {
        HasColorSwatchState *state = editor_state(state_id);
        if (!state)
          return;
        colors::HSV hsv = colors::to_hsv(state->editor_value);
        const unsigned char alpha = state->editor_value.a;
        switch (kind) {
        case EditorSurface::SV:
          hsv.s = std::clamp(hsv.s + static_cast<float>(dir) * 0.01f, 0.f, 1.f);
          set_editor_pending(*state, colors::from_hsv(hsv, alpha));
          return;
        case EditorSurface::Hue:
          hsv.h += static_cast<float>(dir);
          set_editor_pending(*state, colors::from_hsv(hsv, alpha));
          return;
        case EditorSurface::Alpha: {
          Color next = state->editor_value;
          const float a01 = std::clamp(
              next.a / 255.f + static_cast<float>(dir) * 0.01f, 0.f, 1.f);
          next.a = static_cast<unsigned char>(std::round(a01 * 255.f));
          set_editor_pending(*state, next);
          return;
        }
        }
      };
}

AH_DEF bool editor_vertical_keys(UIContextCore &ctx, UIActionPort actions,
                                 HasColorSwatchState &state) {
  if (state.editor_square_id < 0 || !ctx.has_focus(state.editor_square_id))
    return false;
  // Both are asked, in this order, and only while the square holds
  // focus: a repeat bit for each is a held pair cancelling out, not one
  // of them left for tabbing to find.
  float dv = 0.f;
  if (actions.pressed_or_repeat(UIAction::WidgetUp))
    dv += 0.01f;
  if (actions.pressed_or_repeat(UIAction::WidgetDown))
    dv -= 0.01f;
  if (dv == 0.f)
    return false;
  colors::HSV hsv = colors::to_hsv(state.editor_value);
  hsv.v = std::clamp(hsv.v + dv, 0.f, 1.f);
  const Color next = colors::from_hsv(hsv, state.editor_value.a);
  if (same_color(next, state.editor_value))
    return false;
  state.editor_value = next;
  return true;
}

AH_DEF void editor_compare_row(UIContextCore &ctx, EntityParent row_pair,
                               Color before, Color after,
                               const ComponentConfig &config, float item_h) {
  auto row = div(ctx, row_pair,
                 ComponentConfig::inherit_from(config, "color_editor_compare")
                     .with_size(ComponentSize{percent(1.f), pixels(item_h)})
                     .with_flex_direction(FlexDirection::Row)
                     .with_align_items(AlignItems::Center)
                     .with_transparent_bg()
                     .without_border()
                     .with_skip_tabbing(true));
  const Color edge = ctx.theme.from_usage(Theme::Usage::Secondary);
  const auto chip = [&](int child, const std::string &name, Color c) {
    auto cfg = ComponentConfig::inherit_from(config, name)
                   .with_size(ComponentSize{percent(0.14f), pixels(item_h)})
                   .with_custom_background(c)
                   .with_border(edge, std::max(1.f, item_h * 0.04f))
                   .with_corner_radius(4.f)
                   .with_ignore_pointer_events()
                   .with_skip_tabbing(true);
    if (c.a < 255) {
      const Color dark = ctx.theme.from_usage(Theme::Usage::Background);
      const Color light = ctx.theme.from_usage(Theme::Usage::Surface);
      cfg.with_on_draw_bg(
          [dark, light](RectangleType r) { draw_checker(r, dark, light); });
    }
    div(ctx, mk(row.ent(), child), cfg);
  };
  chip(0, "color_editor_before", before);
  chip(1, "color_editor_after", after);
  div(ctx, mk(row.ent(), 2),
      ComponentConfig::inherit_from(config, "color_editor_compare_label")
          .with_size(ComponentSize{percent(0.44f), pixels(item_h)})
          .with_label("Before/after")
          .with_transparent_bg()
          .without_border()
          .with_skip_tabbing(true));
  div(ctx, mk(row.ent(), 3),
      ComponentConfig::inherit_from(config, "color_editor_alpha_value")
          .with_size(ComponentSize{percent(0.28f), pixels(item_h)})
          .with_label(fmt::format(
              "A {}%", static_cast<int>(std::round(after.a / 255.f * 100.f))))
          .with_alignment(TextAlignment::Right)
          .with_transparent_bg()
          .without_border()
          .with_skip_tabbing(true));
}

AH_DEF bool editor_panel(UIContextCore &ctx, UIActionPort actions, HexField hex,
                         EntityParent body_pair, EntityID state_id,
                         HasColorSwatchState &state, Color &value,
                         const EditorLayout &layout,
                         const ComponentConfig &config, float item_h) {
  bool changed = false;
  if (!state.editor_tracking) {
    state.editor_before = value;
    state.editor_value = value;
    state.editor_changed = false;
    state.editor_tracking = true;
  }
  if (state.editor_changed) {
    if (!same_color(state.editor_value, value)) {
      value = state.editor_value;
      changed = true;
    }
    state.editor_changed = false;
  } else if (!same_color(state.editor_value, value)) {
    state.editor_value = value;
  }
  if (editor_vertical_keys(ctx, actions, state)) {
    value = state.editor_value;
    changed = true;
  }

  const Color shown = value;
  const colors::HSV hsv = colors::to_hsv(shown);
  const Color edge = ctx.theme.from_usage(Theme::Usage::Secondary);
  const Color handle_light = ctx.theme.from_usage(Theme::Usage::Font);
  const Color handle_dark = ctx.theme.from_usage(Theme::Usage::Background);
  const float handle_r = std::max(5.f, item_h * 0.19f);

  auto body = vstack(ctx, body_pair,
                     ComponentConfig::inherit_from(config, "color_editor_panel")
                         .with_size(ComponentSize{percent(1.f), percent(1.f)})
                         .with_padding(Padding::all(pixels(layout.pad)))
                         .with_gap(pixels(layout.gap))
                         .with_transparent_bg()
                         .without_border());

  const auto surface_cfg = [&](const std::string &name, float height) {
    return ComponentConfig::inherit_from(config, name)
        .with_size(ComponentSize{percent(1.f), pixels(height)})
        .with_transparent_bg()
        .with_border(edge, std::max(1.f, item_h * 0.04f))
        .with_corner_radius(0.f);
  };

  auto square =
      div(ctx, mk(body.ent(), 0),
          surface_cfg("color_sv_square", layout.square_h)
              .with_consumes_directional_input(true)
              .with_on_draw_bg(
                  [hue = hsv.h](RectangleType r) { draw_sv_square(r, hue); })
              .with_on_draw_fg([s = hsv.s, v = hsv.v, shown, handle_light,
                                handle_dark, handle_r](RectangleType r) {
                draw_editor_handle(
                    Vector2Type{r.x + s * r.width, r.y + (1.f - v) * r.height},
                    handle_r, shown, handle_light, handle_dark);
              }));
  state.editor_square_id = square.id();
  if (!config.disabled)
    attach_editor_surface(square.ent(), state_id, EditorSurface::SV);

  auto hue_strip =
      div(ctx, mk(body.ent(), 1),
          surface_cfg("color_hue_strip", layout.strip_h)
              .with_on_draw_bg([](RectangleType r) { draw_hue_strip(r); })
              .with_on_draw_fg([h01 = hsv.h / 360.f, hue = hsv.h, handle_light,
                                handle_dark, handle_r](RectangleType r) {
                draw_editor_handle(
                    Vector2Type{r.x + h01 * r.width, r.y + r.height * 0.5f},
                    handle_r, colors::from_hsv(colors::HSV{hue, 1.f, 1.f}),
                    handle_light, handle_dark);
              }));
  if (!config.disabled)
    attach_editor_surface(hue_strip.ent(), state_id, EditorSurface::Hue);

  const Color checker_dark = ctx.theme.from_usage(Theme::Usage::Background);
  const Color checker_light = ctx.theme.from_usage(Theme::Usage::Surface);
  auto alpha_strip =
      div(ctx, mk(body.ent(), 2),
          surface_cfg("color_alpha_strip", layout.strip_h)
              .with_on_draw_bg(
                  [shown, checker_dark, checker_light](RectangleType r) {
                    draw_alpha_strip(r, shown, checker_dark, checker_light);
                  })
              .with_on_draw_fg([a01 = shown.a / 255.f, shown, handle_light,
                                handle_dark, handle_r](RectangleType r) {
                draw_editor_handle(
                    Vector2Type{r.x + a01 * r.width, r.y + r.height * 0.5f},
                    handle_r, Color{shown.r, shown.g, shown.b, 255},
                    handle_light, handle_dark);
              }));
  if (!config.disabled)
    attach_editor_surface(alpha_strip.ent(), state_id, EditorSurface::Alpha);

  if (hex.build(mk(body.ent(), 3), state, value, config, item_h)) {
    state.editor_value = value;
    changed = true;
  }
  editor_compare_row(ctx, mk(body.ent(), 4), state.editor_before, value, config,
                     item_h);
  return changed;
}

} // namespace color_swatch_detail

} // namespace imm

} // namespace ui

} // namespace afterhours

namespace afterhours {

namespace ui {

namespace imm {

AH_DEF ElementResult color_swatch_button(UIContextCore &ctx,
                                         EntityParent ep_pair, Color value,
                                         ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);
  const float item_h = color_swatch_detail::row_height(ctx, config);
  const float pad_left = color_swatch_detail::button_pad(ctx, Axis::X);
  const float pad_top = color_swatch_detail::button_pad(ctx, Axis::Y);
  const float chip_w = item_h * 1.5f;
  const float chip_h = std::max(10.f, item_h - 12.f);

  auto btn =
      button(ctx, ep_pair,
             ComponentConfig(config)
                 .with_label("#" + colors::to_hex_string(value, value.a < 255))
                 .with_alignment(TextAlignment::Left)
                 .with_text_inset(pad_left + chip_w + 8.f, 0.f));

  auto chip_config =
      ComponentConfig::inherit_from(config, "color_chip")
          .with_size(ComponentSize{pixels(chip_w), pixels(chip_h)})
          .with_absolute_position(0.f, (item_h - chip_h) * 0.5f - pad_top)
          .with_corner_radius(4.f)
          .with_custom_background(value)
          .with_ignore_pointer_events()
          .with_skip_tabbing(true)
          .with_render_layer(config.render_layer + 1);
  if (value.a < 255) {
    const Color dark = ctx.theme.from_usage(Theme::Usage::Background);
    const Color light = ctx.theme.from_usage(Theme::Usage::Surface);
    chip_config.with_on_draw_bg([dark, light](RectangleType r) {
      color_swatch_detail::draw_checker(r, dark, light);
    });
  }
  div(ctx, mk(btn.ent(), 0), chip_config);
  return btn;
}

AH_DEF ElementResult color_channel_rows(UIContextCore &ctx,
                                        color_swatch_detail::HexField hex,
                                        EntityParent ep_pair, Color &value,
                                        ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);
  const float item_h = color_swatch_detail::row_height(ctx, config);

  auto container =
      div(ctx, ep_pair,
          ComponentConfig::inherit_from(config, "color_channels")
              .with_size(ComponentSize{config.size.x_axis, children(item_h)})
              .with_flex_direction(FlexDirection::Column)
              .with_transparent_bg()
              .without_border());

  colors::HSV hsv = colors::to_hsv(value);
  float channels[4] = {hsv.h / 360.f, hsv.s, hsv.v, value.a / 255.f};
  static constexpr std::array<const char *, 4> names = {
      "color_channel_h", "color_channel_s", "color_channel_v",
      "color_channel_a"};
  static constexpr std::array<const char *, 4> letters = {"H", "S", "V", "A"};
  const std::array<std::string, 4> readouts = {
      std::to_string(static_cast<int>(std::round(hsv.h))),
      fmt::format("{}%", static_cast<int>(std::round(hsv.s * 100.f))),
      fmt::format("{}%", static_cast<int>(std::round(hsv.v * 100.f))),
      fmt::format("{}%", static_cast<int>(std::round(channels[3] * 100.f)))};

  bool changed = false;
  for (int i = 0; i < 4; i++) {
    const size_t idx = static_cast<size_t>(i);
    changed = color_swatch_detail::channel_row(
                  ctx, mk(container.ent(), i), names[idx], letters[idx],
                  readouts[idx], channels[idx], config, item_h) ||
              changed;
  }
  if (changed) {
    hsv.h = channels[0] * 360.f;
    hsv.s = channels[1];
    hsv.v = channels[2];
    value = colors::from_hsv(
        hsv, static_cast<unsigned char>(std::round(channels[3] * 255.f)));
  }

  if (entity.is_missing<HasColorSwatchState>())
    entity.addComponent<HasColorSwatchState>();
  changed = hex.build(mk(container.ent(), 4),
                      entity.template get<HasColorSwatchState>(), value, config,
                      item_h) ||
            changed;

  return ElementResult{changed, entity};
}

AH_DEF ElementResult color_swatch_inline(UIContextCore &ctx,
                                         color_swatch_detail::HexField hex,
                                         EntityParent ep_pair, Color &value,
                                         bool &open, ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);
  const float item_h = color_swatch_detail::row_height(ctx, config);

  auto container =
      div(ctx, ep_pair,
          ComponentConfig::inherit_from(config, "color_swatch_inline")
              .with_size(ComponentSize{config.size.x_axis, children(item_h)})
              .with_flex_direction(FlexDirection::Column)
              .with_transparent_bg()
              .without_border());

  auto button_config = ComponentConfig(config).with_size(
      ComponentSize{percent(1.f), pixels(item_h)});
  if (color_swatch_button(ctx, mk(container.ent(), 0), value, button_config) &&
      !config.disabled)
    open = !open;

  bool changed = false;
  if (open)
    changed = static_cast<bool>(
        color_channel_rows(ctx, hex, mk(container.ent(), 1), value, config));
  return ElementResult{changed, entity};
}

AH_DEF ElementResult color_preset_grid(UIContextCore &ctx,
                                       color_swatch_detail::HexField hex,
                                       EntityParent ep_pair, Color &value,
                                       std::span<const Color> presets,
                                       ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);
  const float item_h = color_swatch_detail::row_height(ctx, config);
  const auto layout =
      color_swatch_detail::preset_layout(item_h, presets.size());

  if (entity.is_missing<HasColorSwatchState>())
    entity.addComponent<HasColorSwatchState>();
  bool picked = false;
  const bool changed = color_swatch_detail::preset_panel(
      ctx, hex, ep_pair, entity.template get<HasColorSwatchState>(), value,
      presets, layout, config, item_h, false, picked);
  return ElementResult{changed, entity};
}

AH_DEF ElementResult color_swatch_presets(
    UIContextCore &ctx, UIActionPort actions, color_swatch_detail::HexField hex,
    EntityParent ep_pair, Color &value, bool &open,
    std::span<const Color> presets, ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);
  const float item_h = color_swatch_detail::row_height(ctx, config);

  auto container =
      div(ctx, ep_pair,
          ComponentConfig::inherit_from(config, "color_swatch_presets")
              .with_size(ComponentSize{config.size.x_axis, children(item_h)})
              .with_flex_direction(FlexDirection::Column)
              .with_transparent_bg()
              .without_border());

  auto &state = entity.template addComponentIfMissing<HasColorSwatchState>();
  // A closed panel never rebuilds the preview, so drop any left over
  // from the dismiss instead of leaving the anchor showing a colour
  // that was never published.
  if (!open)
    state.hover_preview.reset();
  const Color shown = state.hover_preview.value_or(value);
  auto button_config = ComponentConfig(config).with_size(
      ComponentSize{percent(1.f), pixels(item_h)});
  auto btn =
      color_swatch_button(ctx, mk(container.ent(), 0), shown, button_config);
  const RectangleType anchor = btn.ent().template get<UIComponent>().rect();
  if (color_swatch_detail::popover_toggle(
          ctx, state, anchor, static_cast<bool>(btn), open, config.disabled))
    open = !open;

  const auto layout =
      color_swatch_detail::preset_layout(item_h, presets.size());
  auto pop_config =
      ComponentConfig::inherit_from(config, "color_preset_popover")
          .with_size(ComponentSize{pixels(layout.width), pixels(layout.height)})
          .with_border(ctx.theme.from_usage(Theme::Usage::Secondary),
                       std::max(1.f, item_h * 0.04f))
          .with_corner_radius(std::max(2.f, item_h * 0.25f))
          .with_render_layer(config.render_layer + 1);

  bool changed = false;
  if (auto pop = popover(ctx, actions, mk(container.ent(), 1), anchor, open,
                         overlay::Placement::Below, pop_config)) {
    bool picked = false;
    changed = color_swatch_detail::preset_panel(ctx, hex, mk(pop.ent(), 0),
                                                state, value, presets, layout,
                                                config, item_h, true, picked);
    if (picked)
      open = false;
  }
  return ElementResult{changed, entity};
}

AH_DEF ElementResult color_swatch_editor(UIContextCore &ctx,
                                         UIActionPort actions,
                                         color_swatch_detail::HexField hex,
                                         EntityParent ep_pair, Color &value,
                                         bool &open, ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);
  const float item_h = color_swatch_detail::row_height(ctx, config);

  auto container =
      div(ctx, ep_pair,
          ComponentConfig::inherit_from(config, "color_swatch_editor")
              .with_size(ComponentSize{config.size.x_axis, children(item_h)})
              .with_flex_direction(FlexDirection::Column)
              .with_transparent_bg()
              .without_border());

  auto &state = entity.template addComponentIfMissing<HasColorSwatchState>();
  if (!open) {
    state.editor_tracking = false;
    state.editor_changed = false;
    state.editor_square_id = -1;
  }
  auto button_config = ComponentConfig(config).with_size(
      ComponentSize{percent(1.f), pixels(item_h)});
  auto btn =
      color_swatch_button(ctx, mk(container.ent(), 0), value, button_config);
  const RectangleType anchor = btn.ent().template get<UIComponent>().rect();
  if (color_swatch_detail::popover_toggle(
          ctx, state, anchor, static_cast<bool>(btn), open, config.disabled))
    open = !open;

  const auto layout = color_swatch_detail::editor_layout(item_h);
  auto pop_config =
      ComponentConfig::inherit_from(config, "color_editor_popover")
          .with_size(ComponentSize{pixels(layout.width), pixels(layout.height)})
          .with_border(ctx.theme.from_usage(Theme::Usage::Secondary),
                       std::max(1.f, item_h * 0.04f))
          .with_corner_radius(std::max(2.f, item_h * 0.25f))
          .with_render_layer(config.render_layer + 1);

  bool changed = false;
  if (auto pop = popover(ctx, actions, mk(container.ent(), 1), anchor, open,
                         overlay::Placement::Below, pop_config)) {
    changed = color_swatch_detail::editor_panel(
        ctx, actions, hex, mk(pop.ent(), 0), entity.id, state, value, layout,
        config, item_h);
  }
  return ElementResult{changed, entity};
}

} // namespace imm

} // namespace ui

} // namespace afterhours
