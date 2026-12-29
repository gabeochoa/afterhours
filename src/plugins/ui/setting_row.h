#pragma once

#include <algorithm>
#include <optional>
#include <type_traits>
#include <string>
#include <variant>
#include <vector>

#include "../color.h"
#include "component_config.h"
#include "element_result.h"
#include "entity_management.h"
#include "imm_components.h"

namespace afterhours {

namespace ui {

namespace imm {

/// Control type for setting row right-side widget
enum struct SettingRowControlType {
  Toggle,   // Boolean toggle switch (iOS style)
  Stepper,  // < value > arrows for cycling through options
  Slider,   // Inline slider for 0.0-1.0 values
  Integer,  // Stepper over a signed range, without an option list
  Display,  // Read-only value display (no interaction)
  Dropdown, // Opens dropdown
  Custom,   // The caller builds the control (setting_row_custom)
};

/// Configuration for a setting row control value
/// Use the appropriate variant based on control type:
/// - Toggle: bool*
/// - Stepper: pair<size_t*, vector<string>>
/// - Slider: float*
/// - Display: string
struct SettingRowInteger {
  int *value;
  int min_value;
  int max_value;
};

using SettingRowValue =
    std::variant<bool *,                                        // Toggle
                 std::pair<size_t *, std::vector<std::string>>, // Stepper
                 float *,                                       // Slider
                 SettingRowInteger,                             // Integer
                 std::string                                    // Display
                 >;

/// Configuration for the setting row component
struct SettingRowConfig {
  std::string label;
  SettingRowControlType control_type = SettingRowControlType::Display;

  // Optional icon configuration
  std::optional<std::string> icon_text;      // Text/symbol to show in icon
  std::optional<TextureConfig> icon_texture; // Or texture for icon
  std::optional<Color> icon_bg_color;        // Icon background color

  // Row styling
  float row_height = 44.0f;
  float icon_size = 28.0f;
  float icon_margin = 8.0f;
  float label_gap = 12.0f;
  float row_spacing = 6.0f; // Vertical gap between rows

  // Toggle-specific styling
  float toggle_track_width = 44.0f;
  float toggle_track_height = 24.0f;
  float toggle_knob_size = 20.0f;
  Color toggle_on_color{75, 195, 95, 255};  // iOS green
  Color toggle_off_color{85, 90, 100, 255}; // Gray track

  // Stepper-specific styling
  float stepper_arrow_width = 24.0f;
  float stepper_value_width = 80.0f;

  // Slider-specific styling
  float slider_width = 200.0f; // Wider to make track more usable
  float slider_height = 28.0f; // Taller to align better with label text

  // Slot config overrides (only specify what you want to change)
  // These merge with the sensible defaults - no need to specify everything
  std::optional<ComponentConfig> slot_icon_config;
  std::optional<ComponentConfig> slot_label_config;
  std::optional<ComponentConfig> slot_control_config;

  // Fluent builders
  SettingRowConfig &with_label(const std::string &lbl) {
    label = lbl;
    return *this;
  }
  SettingRowConfig &with_control_type(SettingRowControlType type) {
    control_type = type;
    return *this;
  }
  SettingRowConfig &with_icon(const std::string &text) {
    icon_text = text;
    return *this;
  }
  SettingRowConfig &with_icon_texture(const TextureConfig &tex) {
    icon_texture = tex;
    return *this;
  }
  SettingRowConfig &with_icon_bg_color(const Color &color) {
    icon_bg_color = color;
    return *this;
  }
  SettingRowConfig &with_row_height(float h) {
    row_height = h;
    return *this;
  }
  SettingRowConfig &with_toggle_colors(const Color &on_color,
                                       const Color &off_color) {
    toggle_on_color = on_color;
    toggle_off_color = off_color;
    return *this;
  }
  SettingRowConfig &with_slider_width(float w) {
    slider_width = w;
    return *this;
  }

  // Slot config builders - override specific child component styling
  SettingRowConfig &with_icon_config(const ComponentConfig &cfg) {
    slot_icon_config = cfg;
    return *this;
  }
  SettingRowConfig &with_label_config(const ComponentConfig &cfg) {
    slot_label_config = cfg;
    return *this;
  }
  SettingRowConfig &with_control_config(const ComponentConfig &cfg) {
    slot_control_config = cfg;
    return *this;
  }
};

/// What the row hands a custom control. The row has already decided the
/// height, the font and whether the row is disabled, and it enforces those
/// after the callback returns; `config` carries them (with the caller's slot
/// overrides merged in) so a control built from it simply agrees.
struct SettingRowControl {
  float row_height = 44.0f;
  bool disabled = false;
  ComponentConfig config;
};

namespace detail {
// A custom control is ordinary widgets, so it would otherwise be the one
// kind of row that stayed clickable and tabbable when its row said no.
// Hit-testing already refuses an inert subtree; this covers the keyboard
// and HandleClicks, which ask the entity itself.
inline void enforce_row_state(Entity &slot, bool disabled, bool skip_tabbing) {
  if (!slot.has<UIComponent>())
    return;
  for (EntityID child_id : slot.get<UIComponent>().children) {
    OptEntity child = UICollectionHolder::getEntityForID(child_id);
    if (!child.valid())
      continue;
    Entity &e = child.asE();
    if (disabled) {
      e.addComponentIfMissing<IsDisabled>();
      if (e.has<HasLabel>())
        e.get<HasLabel>().set_disabled(true);
    }
    if (skip_tabbing && e.has<UIComponent>())
      e.get<UIComponent>().skip_when_tabbing = true;
    enforce_row_state(e, disabled, skip_tabbing);
  }
}
} // namespace detail

/// Renders a labeled setting row with the pattern:
/// [Icon] Label .............. [Control]
///
/// @param ctx The UI context
/// @param ep_pair Entity-parent pair for hierarchy
/// @param row_config Configuration for the row layout and icon
/// @param value The value reference (must match control_type)
/// @param config Optional ComponentConfig overrides for the row container
/// @return ElementResult - true if value changed, entity reference
///
/// Usage:
/// ```cpp
/// // Toggle setting
/// bool music_on = true;
/// setting_row(ctx, mk(parent),
///             SettingRowConfig{}
///                 .with_label("Music")
///                 .with_control_type(SettingRowControlType::Toggle)
///                 .with_icon("~")
///                 .with_icon_bg_color(Color{85, 175, 125, 255}),
///             &music_on);
///
/// // Stepper setting
/// size_t quality_idx = 2;
/// std::vector<std::string> quality_options = {"Low", "Medium", "High",
/// "Ultra"}; setting_row(ctx, mk(parent),
///             SettingRowConfig{}
///                 .with_label("Quality")
///                 .with_control_type(SettingRowControlType::Stepper),
///             std::make_pair(&quality_idx, quality_options));
///
/// // Slider setting
/// float volume = 0.75f;
/// setting_row(ctx, mk(parent),
///             SettingRowConfig{}
///                 .with_label("Volume")
///                 .with_control_type(SettingRowControlType::Slider),
///             &volume);
/// ```
template <typename ValueT>
ElementResult setting_row(HasUIContext auto &ctx, EntityParent ep_pair,
                          const SettingRowConfig &row_config, ValueT value,
                          ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  // A caller who sized the row already chose its height. Keeping the
  // config's 44px for children put 44px labels inside 37px rows.
  const bool caller_sized_row = !config.size.is_default &&
                                is_exact_size(config.size.y_axis.dim);
  float row_h =
      caller_sized_row ? config.size.y_axis.value : row_config.row_height;
  // Children derive their heights from the row, so they take its unit too.
  // Handing them pixels() put a 44 screen-pixel label in a design row half
  // that tall on a small stage.
  const auto row_px = [&](float value) {
    return caller_sized_row ? with_value(config.size.y_axis, value)
                            : pixels(value);
  };

  // Default size: fill parent width, fixed height
  if (config.size.is_default) {
    config.with_size(ComponentSize{percent(1.0f), row_px((int)row_h)});
  }

  // Default row spacing, only when the caller set no margin of their own:
  // an unconditional with_margin would wipe a caller margin wholesale.
  if (!config.has_margin()) {
    config.with_margin(Margin{.bottom = pixels(row_config.row_spacing)});
  }

  // Guarded like size above. It used to be unconditional, so a caller asking
  // for a bigger face got 22px anyway -- and 22 is under some apps' own
  // accessibility floor.
  if (config.font_size_is_default) {
    config.with_font_size(pixels(22.0f));
  }

  // Use row layout with SpaceBetween - label on left, control on right
  config.flex_direction = FlexDirection::Row;
  config.align_items = AlignItems::Center;
  config.justify_content = JustifyContent::SpaceBetween;

  // Initialize the row container
  init_component(ctx, ep_pair, config, ComponentType::Div, false,
                 "setting_row");

  bool changed = false;

  // ========== ICON (optional) ==========
  bool has_icon =
      row_config.icon_text.has_value() || row_config.icon_texture.has_value();

  if (has_icon) {
    // Build icon with sensible defaults
    auto icon_cfg =
        ComponentConfig{}
            .with_size(ComponentSize{pixels((int)row_config.icon_size),
                                     pixels((int)row_config.icon_size)})
            .with_margin(Margin{.left = pixels(0),
                                .right = pixels(row_config.label_gap)})
            .with_padding(Padding{}) // No padding so text fits
            .with_rounded_corners(std::bitset<4>(0b1111))
            .with_pill() // Circular
            .with_alignment(TextAlignment::Center)
            .with_font(config.font_name, 12.0f) // Small font for icons
            .with_debug_name("setting_row_icon");

    if (row_config.icon_bg_color.has_value()) {
      icon_cfg.with_custom_background(*row_config.icon_bg_color);
    } else {
      icon_cfg.with_background(Theme::Usage::Primary);
    }

    if (row_config.icon_text.has_value()) {
      icon_cfg.with_label(*row_config.icon_text);
      icon_cfg.with_custom_text_color(colors::UI_WHITE);
    }

    if (row_config.icon_texture.has_value()) {
      icon_cfg.with_texture(*row_config.icon_texture);
    }

    // Apply user override if provided
    if (row_config.slot_icon_config) {
      icon_cfg = icon_cfg.apply_overrides(*row_config.slot_icon_config);
    }

    div(ctx, mk(entity), icon_cfg);
  }

  // ========== LABEL ==========
  // Build label with sensible defaults
  // Use children() width so the label only takes as much space as its text.
  // SpaceBetween on the row pushes the label left and the control right.
  auto label_cfg = ComponentConfig{}
                       .with_size(ComponentSize{children(), row_px((int)row_h)})
                       .with_label(row_config.label)
                       .with_alignment(TextAlignment::Left)
                       .with_background(Theme::Usage::None)
                       // The icon and stepper honour config.font_name; the
                       // label is the row's primary text and was the one
                       // stuck on the default face.
                       .with_font(config.font_name.empty()
                                      ? UIComponent::DEFAULT_FONT
                                      : config.font_name,
                                  config.font_size)
                       .with_custom_text_color(
                           config.custom_text_color.value_or(ctx.theme.font))
                       .with_debug_name("setting_row_label");

  // Apply user override if provided
  if (row_config.slot_label_config) {
    label_cfg = label_cfg.apply_overrides(*row_config.slot_label_config);
  }

  div(ctx, mk(entity), label_cfg);

  // ========== CONTROL (right side) ==========
  switch (row_config.control_type) {
  case SettingRowControlType::Toggle: {
    // Expect bool* value
    if constexpr (std::is_same_v<ValueT, bool *>) {
      // Build toggle with sensible defaults
      // Use children() sizing to let the container fit the toggle_switch's
      // internal sizing (which uses h720() for resolution scaling)
      // The margin belongs in the chain, ahead of the merge below: it used
      // to be set after, which overwrote whatever the caller asked for.
      auto toggle_cfg = ComponentConfig{}
                            .with_size(ComponentSize{children(), children()})
                            .with_margin(Margin{.right = pixels(4)})
                            // The row's own toggle fields, which were stated
                            // here and read nowhere: every setting row drew
                            // the library's 52x28 in the theme accent
                            // whatever this config said. A slot override
                            // below still wins.
                            .with_toggle_style(ToggleStyle{
                                .track_w = row_config.toggle_track_width,
                                .track_h = row_config.toggle_track_height,
                                .pad = std::max(
                                    0.f, (row_config.toggle_track_height -
                                          row_config.toggle_knob_size) *
                                             0.5f),
                                .track_on = row_config.toggle_on_color,
                                .track_off = row_config.toggle_off_color})
                            .with_debug_name("setting_row_toggle");

      // Apply user override if provided
      if (row_config.slot_control_config) {
        toggle_cfg =
            toggle_cfg.apply_overrides(*row_config.slot_control_config);
      }

      auto toggle_result = toggle_switch(ctx, mk(entity), *value, toggle_cfg);

      if (toggle_result) {
        changed = true;
      }
    }
    break;
  }

  // TODO add a component for this that we can use instead of biulding one
  case SettingRowControlType::Stepper: {
    // Expect pair<size_t*, vector<string>> value
    if constexpr (std::is_same_v<
                      ValueT, std::pair<size_t *, std::vector<std::string>>>) {
      auto stepper_cfg =
          ComponentConfig{}
              .with_size(ComponentSize{
                  pixels(row_config.stepper_arrow_width * 2 +
                             row_config.stepper_value_width,
                         0.5f),
                  row_px(std::max(1.f, row_h - 8.f))})
              .with_font(config.font_name, config.font_size)
              .with_min_width(pixels(72.f))
              .with_debug_name("setting_row_stepper");

      if (row_config.slot_control_config) {
        stepper_cfg =
            stepper_cfg.apply_overrides(*row_config.slot_control_config);
      }

      if (stepper(ctx, mk(entity), value.second, *value.first, stepper_cfg))
        changed = true;
    }
    break;
  }

  case SettingRowControlType::Integer: {
    if constexpr (std::is_same_v<ValueT, SettingRowInteger>) {
      auto stepper_cfg =
          ComponentConfig{}
              .with_size(ComponentSize{
                  pixels(row_config.stepper_arrow_width * 2 +
                             row_config.stepper_value_width,
                         0.5f),
                  row_px(std::max(1.f, row_h - 8.f))})
              .with_font(config.font_name, config.font_size)
              .with_min_width(pixels(72.f))
              .with_debug_name("setting_row_stepper");
      if (row_config.slot_control_config)
        stepper_cfg =
            stepper_cfg.apply_overrides(*row_config.slot_control_config);
      if (integer_stepper(ctx, mk(entity), *value.value, value.min_value,
                          value.max_value, stepper_cfg))
        changed = true;
    }
    break;
  }

  case SettingRowControlType::Slider: {
    // Expect float* value
    if constexpr (std::is_same_v<ValueT, float *>) {
      // Build slider - no label means compact mode (no left label area)
      // Preferred width, not a promise: strictness below 1 lets autolayout
      // give the label its text first and shrink the track into what's left.
      auto slider_cfg =
          ComponentConfig{}
              .with_size(ComponentSize{
                  pixels(row_config.slider_width, 0.5f),
                  row_px(std::min(row_config.slider_height, row_h))})
              .with_font(config.font_name, config.font_size)
              .with_min_width(pixels(64.f))
              .with_debug_name("setting_row_slider");

      // Apply user override if provided
      if (row_config.slot_control_config) {
        slider_cfg =
            slider_cfg.apply_overrides(*row_config.slot_control_config);
      }

      float slider_value = *value;
      // Show value on handle
      if (auto result = slider(ctx, mk(entity), slider_value, slider_cfg,
                               SliderHandleValueLabelPosition::OnHandle);
          result) {
        *value = slider_value;
        changed = true;
      }
    }
    break;
  }

  case SettingRowControlType::Display: {
    // Expect string value
    if constexpr (std::is_same_v<ValueT, std::string>) {
      // Build display with sensible defaults
      auto display_cfg =
          ComponentConfig{}
              .with_label(value)
              .with_size(ComponentSize{children(), row_px((int)row_h - 8)})
              .with_background(Theme::Usage::None)
              .with_custom_text_color(ctx.theme.font_muted)
              .with_alignment(TextAlignment::Right)
              .with_font(config.font_name, config.font_size)
              .with_debug_name("setting_row_display");

      // Apply user override if provided
      if (row_config.slot_control_config) {
        display_cfg =
            display_cfg.apply_overrides(*row_config.slot_control_config);
      }

      div(ctx, mk(entity), display_cfg);
    }
    break;
  }

  case SettingRowControlType::Dropdown: {
    // Expect pair<size_t*, vector<string>> value (same as Stepper)
    if constexpr (std::is_same_v<
                      ValueT, std::pair<size_t *, std::vector<std::string>>>) {
      size_t *idx_ptr = value.first;
      const auto &options = value.second;

      // Build dropdown with sensible defaults
      auto dropdown_cfg =
          ComponentConfig{}
              // 120 is a floor, not a cage: the drawn triangle reserves
              // real space now, and Italiano shouldn't earn a red stripe.
              .with_size(ComponentSize{children(120.f),
                                   row_px(std::max(1.f, row_h - 4.f))})
              // The row's face, as the stepper and display already take.
              // Without it a scaled app default outgrew this fixed box.
              .with_font(config.font_name, config.font_size)
              .with_min_width(pixels(72.f))
              .with_debug_name("setting_row_dropdown");

      // Apply user override if provided
      if (row_config.slot_control_config) {
        dropdown_cfg =
            dropdown_cfg.apply_overrides(*row_config.slot_control_config);
      }

      if (auto result =
              dropdown(ctx, mk(entity), options, *idx_ptr, dropdown_cfg);
          result) {
        changed = true;
      }
    }
    break;
  }

  case SettingRowControlType::Custom: {
    if constexpr (std::is_invocable_v<ValueT &, decltype(ctx), Entity &,
                                      const SettingRowControl &>) {
      // Slot overrides restyle the control, as they do for the built-ins.
      // Height, disabled and tabbing are re-pinned afterwards because they
      // belong to the row: a slot config asking for a 90px control in a
      // 44px row would otherwise just overflow its neighbours.
      auto control_cfg =
          ComponentConfig::inherit_from(config, "setting_row_custom");
      control_cfg.with_size(ComponentSize{
                        children(), pixels(std::max(1.f, row_h - 8.f))})
          .with_alignment(TextAlignment::Center);
      if (row_config.slot_control_config)
        control_cfg =
            control_cfg.apply_overrides(*row_config.slot_control_config);
      control_cfg.size.y_axis = pixels(std::max(1.f, row_h - 8.f));
      control_cfg.disabled = config.disabled;
      control_cfg.skip_when_tabbing = config.skip_when_tabbing;

      auto slot_cfg = ComponentConfig{}
                          .with_size(ComponentSize{children(),
                                                   pixels((int)row_h)})
                          .with_background(Theme::Usage::None)
                          .with_overflow(Overflow::Hidden, Axis::Y)
                          .with_debug_name("setting_row_control");
      slot_cfg.flex_direction = FlexDirection::Row;
      slot_cfg.align_items = AlignItems::Center;
      slot_cfg.justify_content = JustifyContent::FlexEnd;
      slot_cfg.disabled = config.disabled;
      slot_cfg.inert = config.disabled;
      auto slot = div(ctx, mk(entity), slot_cfg);

      const SettingRowControl control{row_h, config.disabled, control_cfg};
      const bool reported = static_cast<bool>(value(ctx, slot.ent(), control));
      detail::enforce_row_state(slot.ent(), config.disabled,
                                config.skip_when_tabbing);
      changed = reported && !config.disabled;
    }
    break;
  }
  }

  return {changed, entity};
}

// ========== Convenience overloads ==========
// Each takes the row config last, so slot sizes and overrides are reachable
// without dropping to setting_row() itself.

namespace detail {
inline SettingRowConfig prepare_row(SettingRowConfig row,
                                    const std::string &label,
                                    SettingRowControlType type,
                                    const std::string &icon, Color icon_color) {
  row.with_label(label).with_control_type(type);
  if (!icon.empty())
    row.with_icon(icon).with_icon_bg_color(icon_color);
  return row;
}
} // namespace detail

/// Toggle setting row (bool value)
inline ElementResult
setting_row_toggle(HasUIContext auto &ctx, EntityParent ep_pair,
                   const std::string &label, bool &value,
                   const std::string &icon = "",
                   Color icon_color = colors::soft_green,
                   ComponentConfig config = ComponentConfig(),
                   SettingRowConfig row_config = SettingRowConfig()) {
  row_config = detail::prepare_row(row_config, label, SettingRowControlType::Toggle, icon, icon_color);
  return setting_row(ctx, ep_pair, row_config, &value, config);
}

/// Stepper setting row (index into options)
inline ElementResult setting_row_stepper(
    HasUIContext auto &ctx, EntityParent ep_pair, const std::string &label,
    size_t &option_idx, const std::vector<std::string> &options,
    const std::string &icon = "", Color icon_color = colors::soft_blue,
    ComponentConfig config = ComponentConfig(),
                   SettingRowConfig row_config = SettingRowConfig()) {
  row_config = detail::prepare_row(row_config, label, SettingRowControlType::Stepper, icon, icon_color);
  return setting_row(ctx, ep_pair, row_config,
                     std::make_pair(&option_idx, options), config);
}

/// Dropdown setting row (select from options)
inline ElementResult setting_row_dropdown(
    HasUIContext auto &ctx, EntityParent ep_pair, const std::string &label,
    size_t &option_idx, const std::vector<std::string> &options,
    const std::string &icon = "", Color icon_color = colors::soft_blue,
    ComponentConfig config = ComponentConfig(),
                   SettingRowConfig row_config = SettingRowConfig()) {
  row_config = detail::prepare_row(row_config, label, SettingRowControlType::Dropdown, icon, icon_color);
  return setting_row(ctx, ep_pair, row_config,
                     std::make_pair(&option_idx, options), config);
}

/// Slider setting row (float 0.0-1.0)
inline ElementResult
setting_row_slider(HasUIContext auto &ctx, EntityParent ep_pair,
                   const std::string &label, float &value,
                   const std::string &icon = "",
                   Color icon_color = colors::soft_red,
                   ComponentConfig config = ComponentConfig(),
                   SettingRowConfig row_config = SettingRowConfig()) {
  row_config = detail::prepare_row(row_config, label, SettingRowControlType::Slider, icon, icon_color);
  return setting_row(ctx, ep_pair, row_config, &value, config);
}

/// Integer setting row (signed range, no option list)
inline ElementResult setting_row_integer(
    HasUIContext auto &ctx, EntityParent ep_pair, const std::string &label,
    int &value, int min_value, int max_value, const std::string &icon = "",
    Color icon_color = colors::soft_blue,
    ComponentConfig config = ComponentConfig(),
    SettingRowConfig row_config = SettingRowConfig()) {
  row_config = detail::prepare_row(row_config, label,
                                   SettingRowControlType::Integer, icon,
                                   icon_color);
  return setting_row(ctx, ep_pair, row_config,
                     SettingRowInteger{&value, min_value, max_value}, config);
}

/// Display-only setting row (read-only string)
inline ElementResult
setting_row_display(HasUIContext auto &ctx, EntityParent ep_pair,
                    const std::string &label, const std::string &value,
                    const std::string &icon = "",
                    Color icon_color = colors::soft_purple,
                    ComponentConfig config = ComponentConfig(),
                   SettingRowConfig row_config = SettingRowConfig()) {
  row_config = detail::prepare_row(row_config, label, SettingRowControlType::Display, icon, icon_color);
  return setting_row(ctx, ep_pair, row_config, value, config);
}

/// A setting row whose control the caller builds: teal LCD readouts,
/// segmented keycap chips, a fader with its own fill pass -- the screens that
/// hand-built every row because a slot config could restyle a toggle but
/// never replace it.
///
/// The callback receives the context, the slot entity to build under, and a
/// SettingRowControl carrying the row's height, disabled state and a config
/// to build from. It returns whether the value changed, as a bool or an
/// ElementResult, and the row reports exactly that -- a click on the already
/// selected chip stays false if the callback says so. Height, disabled and
/// tabbing stay with the row either way.
///
/// ```cpp
/// setting_row_custom(ctx, mk(parent), "Difficulty",
///     [&](auto &ctx, Entity &slot, const SettingRowControl &ctl) {
///       bool changed = false;
///       for (int i = 0; i < 3; ++i)
///         if (button(ctx, mk(slot, i), chip(ctl, i)) && difficulty != i)
///           difficulty = i, changed = true;
///       return changed;
///     });
/// ```
template <typename Fn>
ElementResult setting_row_custom(HasUIContext auto &ctx, EntityParent ep_pair,
                                 const std::string &label, Fn &&callback,
                                 const std::string &icon = "",
                                 Color icon_color = colors::soft_blue,
                                 ComponentConfig config = ComponentConfig(),
                                 SettingRowConfig row_config = SettingRowConfig()) {
  row_config = detail::prepare_row(row_config, label,
                                   SettingRowControlType::Custom, icon,
                                   icon_color);
  return setting_row(ctx, ep_pair, row_config,
                     std::forward<Fn>(callback), config);
}

} // namespace imm

} // namespace ui

} // namespace afterhours
