#pragma once

#include <algorithm>
#include <array>
#include <cassert>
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

namespace afterhours {

namespace ui {

namespace imm {

namespace detail {

inline size_t prev_index(size_t current, size_t total) {
  assert(total > 0 && "prev_index requires at least one item");
  if (total == 0)
    return 0;
  return (current == 0) ? total - 1 : current - 1;
}

inline size_t next_index(size_t current, size_t total) {
  assert(total > 0 && "next_index requires at least one item");
  if (total == 0)
    return 0;
  return (current + 1) % total;
}

// Stale caller selection: error at the source, then clamp so no build reads OOB.
inline void clamp_selection_index(size_t &index, size_t count,
                                  const char *widget) {
  if (count == 0 || index < count)
    return;
  log_error("{}: selection index {} out of range for {} options; "
            "clamping to {}",
            widget, index, count, count - 1);
  index = count - 1;
}

// One Tab stop whose arrows move between children, with the ring on the
// selected child rather than the whole widget.
inline HasTray &init_widget_tray(Entity &entity, bool disabled) {
  entity.addComponentIfMissing<HasClickListener>([](Entity &) {});
  entity.addComponentIfMissing<ConsumesDirectionalInput>();
  HasTray &tray = entity.addComponentIfMissing<HasTray>();
  if (disabled)
    entity.addComponentIfMissing<SkipWhenTabbing>();
  else
    entity.removeComponentIfExists<SkipWhenTabbing>();
  entity.removeComponentIfExists<FocusClusterRoot>();
  return tray;
}

} // namespace detail

// ============================================================================
// imm::primitive — Stateless building blocks
//
// These take mutable references and flip/update them on interaction.
// No ECS state components are created. Caller owns all state.
// Signature convention: (ctx, ep_pair, config, &mutable_state...)
//
// TODO: Consider moving existing primitives (div, button, sprite, image)
//       into this namespace (breaking change for existing users).
// TODO: Consider whether stateful convenience wrappers should live in
//       imm::stateful namespace long-term.
// ============================================================================
namespace primitive {

/// A button that flips a bool on click. Stateless — caller owns the bool.
/// Returns ElementResult where bool() == true when value changed this frame.
///
/// Usage:
/// ```cpp
/// bool my_value = false;
/// if (primitive::toggle_button(ctx, mk(parent),
///         ComponentConfig{}.with_label(my_value ? "ON" : "OFF"),
///         my_value)) {
///     // value was flipped this frame
/// }
/// ```
ElementResult toggle_button(HasUIContext auto &ctx, EntityParent ep_pair,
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
      config.with_border(original_bg,
                         h720(2.0f));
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

ElementResult div(HasUIContext auto &ctx, EntityParent ep_pair,
                  ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  if (config.size.is_default && config.label.empty())
    config.with_size(ComponentSize{children(), children()});
  if (config.size.is_default && !config.label.empty())
    config.with_size(ComponentSize{children(default_component_size.x),
                                   children(default_component_size.y)});

  init_component(ctx, ep_pair, config, ComponentType::Div);

  return {true, entity};
}

namespace detail {
inline ElementResult label_impl(HasUIContext auto &ctx, EntityParent ep_pair,
                                const std::string &text,
                                ComponentConfig config, Theme::Usage usage) {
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

/// Static text label; ignores pointer events. Font/size fall back to
/// UIStylingDefaults; an explicit config value wins.
ElementResult label(HasUIContext auto &ctx, EntityParent ep_pair,
                    const std::string &text,
                    ComponentConfig config = ComponentConfig()) {
  return detail::label_impl(ctx, ep_pair, text, config, Theme::Usage::Font);
}

/// label() in the theme's muted font colour.
ElementResult label_muted(HasUIContext auto &ctx, EntityParent ep_pair,
                          const std::string &text,
                          ComponentConfig config = ComponentConfig()) {
  return detail::label_impl(ctx, ep_pair, text, config,
                            Theme::Usage::FontMuted);
}


// A line across its own rect, endpoints normalized 0..1 in rect space.
// With no explicit size, each axis any of the widget's lines spans fills
// the parent and each axis none of them spans is as thick as the thickest
// line: a horizontal rule stays a thin full-width bar, a vertical one a
// thin full-height bar, and a diagonal or a cross (this line plus a
// with_line on the config) gets a full box instead of collapsing into the
// `thickness`-tall strip a fixed height would give it. Pass with_size(...)
// for a fixed box (the example's 180x140 diagonal).
ElementResult line(HasUIContext auto &ctx, EntityParent ep_pair,
                   Vector2Type from, Vector2Type to, Color color,
                   float thickness = 1.f,
                   ComponentConfig config = ComponentConfig()) {
  config.with_line(from, to, color, thickness);
  if (config.size.is_default) {
    bool spans_x = false, spans_y = false;
    float thickest = thickness;
    for (const LineStroke &stroke : config.lines) {
      spans_x = spans_x || stroke.to.x != stroke.from.x;
      spans_y = spans_y || stroke.to.y != stroke.from.y;
      thickest = std::max(thickest, stroke.thickness);
    }
    config.with_size(ComponentSize{
        spans_x ? percent(1.f) : pixels(thickest),
        spans_y ? percent(1.f) : pixels(thickest)});
  }
  return div(ctx, ep_pair, config);
}

ElementResult image(HasUIContext auto &ctx, EntityParent ep_pair,
                    ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  init_component(ctx, ep_pair, config, ComponentType::Image, false, "image");

  return {false, entity};
}

ElementResult sprite(HasUIContext auto &ctx, EntityParent ep_pair,
                     afterhours::texture_manager::Texture texture,
                     ComponentConfig config = ComponentConfig()) {
  afterhours::texture_manager::Rectangle full_rect{
      0, 0, static_cast<float>(texture.width),
      static_cast<float>(texture.height)};
  return sprite(ctx, ep_pair, texture, full_rect, config);
}

ElementResult sprite(HasUIContext auto &ctx, EntityParent ep_pair,
                     afterhours::texture_manager::Texture texture,
                     afterhours::texture_manager::Rectangle source_rect,
                     ComponentConfig config = ComponentConfig()) {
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

inline ElementResult
image_button(HasUIContext auto &ctx, EntityParent ep_pair,
             afterhours::texture_manager::Texture texture,
             afterhours::texture_manager::Rectangle source_rect,
             ComponentConfig config = ComponentConfig()) {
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
