#pragma once

// Primitives: div, label, line, image, sprite and the stateless toggle.
// Included by imm_primitives.h in header-only mode, and by
// src/lib/ui_imm_primitives.cpp in compiled mode. See docs/compiled_mode.md.

#include "imm_primitives.h"

namespace afterhours {

namespace ui {

namespace imm {

namespace primitive {

AH_DEF ElementResult toggle_button(UIContextCore &ctx, EntityParent ep_pair,
                                   ComponentConfig config, bool &value) {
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

  init_component(ctx, ep_pair, config, ComponentType::Button, true,
                 "toggle_button");

  entity.get<UIComponent>().flex_direction = config.flex_direction;

  if (!entity.toggleComponent<HasClickListener>(!config.disabled,
                                                [](Entity &) {}))
    return ElementResult{false, entity, value};

  bool clicked = entity.get<HasClickListener>().down;
  if (clicked) {
    value = !value;
  }

  return ElementResult{clicked, entity, value};
}

} // namespace primitive

} // namespace imm

} // namespace ui

} // namespace afterhours

namespace afterhours {

namespace ui {

namespace imm {

AH_DEF ElementResult div(UIContextCore &ctx, EntityParent ep_pair,
                         ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);

  if (config.size.is_default && config.label.empty())
    config.with_size(ComponentSize{children(), children()});
  if (config.size.is_default && !config.label.empty())
    config.with_size(ComponentSize{children(default_component_size.x),
                                   children(default_component_size.y)});

  init_component(ctx, ep_pair, config, ComponentType::Div);

  return {true, entity};
}

} // namespace imm

} // namespace ui

} // namespace afterhours

namespace afterhours {

namespace ui {

namespace imm {

namespace detail {

AH_DEF ElementResult label_impl(UIContextCore &ctx, EntityParent ep_pair,
                                const std::string &text, ComponentConfig config,
                                Theme::Usage usage) {
  config.with_label(text);
  if (!config.has_font_override())
    config.font_name = UIStylingDefaults::get().resolved_font_name();
  if (config.font_size_is_default)
    config.font_size = UIStylingDefaults::get().default_font_size;
  if (config.label_alignment == TextAlignment::None)
    config.with_alignment(TextAlignment::Left);
  if (!config.has_text_color_override())
    config.with_text_color(usage);
  config.with_ignore_pointer_events();
  return div(ctx, ep_pair, config);
}

} // namespace detail

} // namespace imm

} // namespace ui

} // namespace afterhours

namespace afterhours {

namespace ui {

namespace imm {

AH_DEF ElementResult label(UIContextCore &ctx, EntityParent ep_pair,
                           const std::string &text, ComponentConfig config) {
  return detail::label_impl(ctx, ep_pair, text, config, Theme::Usage::Font);
}

AH_DEF ElementResult label_muted(UIContextCore &ctx, EntityParent ep_pair,
                                 const std::string &text,
                                 ComponentConfig config) {
  return detail::label_impl(ctx, ep_pair, text, config,
                            Theme::Usage::FontMuted);
}

AH_DEF ElementResult line(UIContextCore &ctx, EntityParent ep_pair,
                          Vector2Type from, Vector2Type to, Color color,
                          float thickness, ComponentConfig config) {
  config.with_line(from, to, color, thickness);
  if (config.size.is_default) {
    bool spans_x = false, spans_y = false;
    float thickest = thickness;
    for (const LineStroke &stroke : config.lines) {
      spans_x = spans_x || stroke.to.x != stroke.from.x;
      spans_y = spans_y || stroke.to.y != stroke.from.y;
      thickest = std::max(thickest, stroke.thickness);
    }
    config.with_size(ComponentSize{spans_x ? percent(1.f) : pixels(thickest),
                                   spans_y ? percent(1.f) : pixels(thickest)});
  }
  return div(ctx, ep_pair, config);
}

AH_DEF ElementResult image(UIContextCore &ctx, EntityParent ep_pair,
                           ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);

  init_component(ctx, ep_pair, config, ComponentType::Image, false, "image");

  return {false, entity};
}

AH_DEF ElementResult sprite(UIContextCore &ctx, EntityParent ep_pair,
                            afterhours::texture_manager::Texture texture,
                            ComponentConfig config) {
  afterhours::texture_manager::Rectangle full_rect{
      0, 0, static_cast<float>(texture.width),
      static_cast<float>(texture.height)};
  return sprite(ctx, ep_pair, texture, full_rect, config);
}

AH_DEF ElementResult sprite(UIContextCore &ctx, EntityParent ep_pair,
                            afterhours::texture_manager::Texture texture,
                            afterhours::texture_manager::Rectangle source_rect,
                            ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);

  init_component(ctx, ep_pair, config, ComponentType::Image, false, "sprite");

  auto alignment = config.image_alignment.value_or(
      afterhours::texture_manager::HasTexture::Alignment::Center);
  auto &img = entity.addComponentIfMissing<ui::HasImage>(texture, source_rect,
                                                         alignment);
  img.texture = texture;
  img.source_rect = source_rect;
  img.alignment = alignment;
  img.filter = config.image_filter;

  return {false, entity};
}

AH_DEF ElementResult
image_button(UIContextCore &ctx, EntityParent ep_pair,
             afterhours::texture_manager::Texture texture,
             afterhours::texture_manager::Rectangle source_rect,
             ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);

  init_component(ctx, ep_pair, config, ComponentType::Image, true,
                 "image_button");

  auto alignment = config.image_alignment.value_or(
      afterhours::texture_manager::HasTexture::Alignment::Center);
  auto &img = entity.addComponentIfMissing<ui::HasImage>(texture, source_rect,
                                                         alignment);
  img.texture = texture;
  img.source_rect = source_rect;
  img.alignment = alignment;
  img.filter = config.image_filter;

  entity.addComponentIfMissing<HasClickListener>([](Entity &) {});
  return ElementResult{entity.get<HasClickListener>().down, entity};
}

} // namespace imm

} // namespace ui

} // namespace afterhours
