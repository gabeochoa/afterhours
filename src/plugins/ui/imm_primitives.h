#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <bitset>
#include <chrono>
#include <fstream>
#include <string>
#include <utility>

#include "../../config.h"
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
ElementResult toggle_button(UIContextCore &ctx, EntityParent ep_pair,
                            ComponentConfig config, bool &value);

ElementResult toggle_button(HasUIContext auto &ctx, EntityParent ep_pair,
                            ComponentConfig config, bool &value) {
  return toggle_button(ctx.core(), ep_pair, std::move(config), value);
}

} // namespace primitive

ElementResult div(UIContextCore &ctx, EntityParent ep_pair,
                  ComponentConfig config = ComponentConfig());

ElementResult div(HasUIContext auto &ctx, EntityParent ep_pair,
                  ComponentConfig config = ComponentConfig()) {
  return div(ctx.core(), ep_pair, std::move(config));
}

namespace detail {
ElementResult label_impl(UIContextCore &ctx, EntityParent ep_pair,
                         const std::string &text, ComponentConfig config,
                         Theme::Usage usage);

inline ElementResult label_impl(HasUIContext auto &ctx, EntityParent ep_pair,
                                const std::string &text, ComponentConfig config,
                                Theme::Usage usage) {
  return label_impl(ctx.core(), ep_pair, text, std::move(config), usage);
}
} // namespace detail

/// Static text label; ignores pointer events. Font/size fall back to
/// UIStylingDefaults; an explicit config value wins.
ElementResult label(UIContextCore &ctx, EntityParent ep_pair,
                    const std::string &text,
                    ComponentConfig config = ComponentConfig());

ElementResult label(HasUIContext auto &ctx, EntityParent ep_pair,
                    const std::string &text,
                    ComponentConfig config = ComponentConfig()) {
  return label(ctx.core(), ep_pair, text, std::move(config));
}

/// label() in the theme's muted font colour.
ElementResult label_muted(UIContextCore &ctx, EntityParent ep_pair,
                          const std::string &text,
                          ComponentConfig config = ComponentConfig());

ElementResult label_muted(HasUIContext auto &ctx, EntityParent ep_pair,
                          const std::string &text,
                          ComponentConfig config = ComponentConfig()) {
  return label_muted(ctx.core(), ep_pair, text, std::move(config));
}


// A line across its own rect, endpoints normalized 0..1 in rect space.
// With no explicit size, each axis any of the widget's lines spans fills
// the parent and each axis none of them spans is as thick as the thickest
// line: a horizontal rule stays a thin full-width bar, a vertical one a
// thin full-height bar, and a diagonal or a cross (this line plus a
// with_line on the config) gets a full box instead of collapsing into the
// `thickness`-tall strip a fixed height would give it. Pass with_size(...)
// for a fixed box (the example's 180x140 diagonal).
ElementResult line(UIContextCore &ctx, EntityParent ep_pair, Vector2Type from,
                   Vector2Type to, Color color, float thickness = 1.f,
                   ComponentConfig config = ComponentConfig());

ElementResult line(HasUIContext auto &ctx, EntityParent ep_pair,
                   Vector2Type from, Vector2Type to, Color color,
                   float thickness = 1.f,
                   ComponentConfig config = ComponentConfig()) {
  return line(ctx.core(), ep_pair, from, to, color, thickness,
              std::move(config));
}

ElementResult image(UIContextCore &ctx, EntityParent ep_pair,
                    ComponentConfig config = ComponentConfig());

ElementResult image(HasUIContext auto &ctx, EntityParent ep_pair,
                    ComponentConfig config = ComponentConfig()) {
  return image(ctx.core(), ep_pair, std::move(config));
}

ElementResult sprite(UIContextCore &ctx, EntityParent ep_pair,
                     afterhours::texture_manager::Texture texture,
                     ComponentConfig config = ComponentConfig());

ElementResult sprite(HasUIContext auto &ctx, EntityParent ep_pair,
                     afterhours::texture_manager::Texture texture,
                     ComponentConfig config = ComponentConfig()) {
  return sprite(ctx.core(), ep_pair, texture, std::move(config));
}

ElementResult sprite(UIContextCore &ctx, EntityParent ep_pair,
                     afterhours::texture_manager::Texture texture,
                     afterhours::texture_manager::Rectangle source_rect,
                     ComponentConfig config = ComponentConfig());

ElementResult sprite(HasUIContext auto &ctx, EntityParent ep_pair,
                     afterhours::texture_manager::Texture texture,
                     afterhours::texture_manager::Rectangle source_rect,
                     ComponentConfig config = ComponentConfig()) {
  return sprite(ctx.core(), ep_pair, texture, source_rect, std::move(config));
}

ElementResult image_button(UIContextCore &ctx, EntityParent ep_pair,
                           afterhours::texture_manager::Texture texture,
                           afterhours::texture_manager::Rectangle source_rect,
                           ComponentConfig config = ComponentConfig());

inline ElementResult
image_button(HasUIContext auto &ctx, EntityParent ep_pair,
             afterhours::texture_manager::Texture texture,
             afterhours::texture_manager::Rectangle source_rect,
             ComponentConfig config = ComponentConfig()) {
  return image_button(ctx.core(), ep_pair, texture, source_rect,
                      std::move(config));
}


} // namespace imm

} // namespace ui

} // namespace afterhours

#ifndef AH_COMPILED
#include "imm_primitives_impl.h"
#endif
