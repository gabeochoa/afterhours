#pragma once

#include <cmath>
#include <map>
#include <optional>
#include <string>

#include "components.h"
#include "layout_types.h"
#include "text_selection.h"
#include "ui_collection.h"
#include "ui_core_components.h"
#include "pseudo_locale.h"
#include "theme.h"
#include "validation_config.h"

namespace afterhours {

namespace ui {

// Full type in context.h; HasUIContext below only needs the name.
template <typename InputAction> struct UIContext;

namespace imm {

// Minimum touch target size for accessibility (WCAG 2.5.5 Target Size)
// All interactive elements should be at least 44x44px to ensure usability
// on touch devices and for users with motor impairments.
static constexpr float MIN_TOUCH_TARGET = 44.0f;

static Vector2Type default_component_size = {200.f, 50.f};

// Mode-aware spacing: logical pixels in Adaptive mode, or a lazy fraction
// of screen height in Proportional mode, independent of the layout axis.
// See docs/30_adaptive_scaling.md Design Decision #2.
struct DefaultSpacing {
  static bool is_adaptive();
  static Size resolve(float value) {
    return is_adaptive() ? pixels(value) : screen_height_pct(value / 720.f);
  }
  static Size micro() { return resolve(4.f); }
  static Size tiny() { return resolve(8.f); }
  static Size small() { return resolve(16.f); }
  static Size medium() { return resolve(24.f); }
  static Size large() { return resolve(32.f); }
  static Size xlarge() { return resolve(48.f); }
  static Size container() { return resolve(64.f); }
};

// Mode-aware typography: returns pixels() in Adaptive mode (scales with
// ui_scale), h720() in Proportional mode (scales with resolution).
struct TypographyScale {
  static constexpr float BASE_SIZE_720P = 20.0f;
  static constexpr float RATIO = 1.25f;
  // Lowered from 18.67 to allow decorative/secondary text at smaller sizes
  // while still ensuring body text remains readable
  static constexpr float MIN_ACCESSIBLE_SIZE_720P = 16.0f;

  static Size size(int level) {
    float px_size = BASE_SIZE_720P * std::pow(RATIO, level);
    return DefaultSpacing::is_adaptive() ? pixels(px_size) : h720(px_size);
  }

  static Size base() {
    return DefaultSpacing::is_adaptive() ? pixels(BASE_SIZE_720P)
                                         : h720(BASE_SIZE_720P);
  }
  static Size min_accessible() {
    return DefaultSpacing::is_adaptive() ? pixels(MIN_ACCESSIBLE_SIZE_720P)
                                         : h720(MIN_ACCESSIBLE_SIZE_720P);
  }

  static float compute_line_height(float font_size_px_720p) {
    return font_size_px_720p * 1.5f;
  }
};

enum class SliderHandleValueLabelPosition {
  None,            // No label
  OnHandle,        // Show the value on the handle
  WithLabel,       // Show the main label with the value
  WithLabelNewLine // Show the main label with the value on a separate line
};

// Component type enum for styling defaults
enum struct ComponentType {
  Button,
  ButtonGroup,
  Div,
  Slider,
  Checkbox,
  CheckboxNoLabel,
  Dropdown,
  Pagination,
  NavigationBar,
  CheckboxGroup,
  Image,
  Separator,
  TextInput,
  CircularProgress,
  ToggleSwitch,
  TabContainer,
  SegmentedControl,
  DecorativeFrame,
  Stepper,
  Rating,
  Tray,
  Alert,
};

// Forward declaration - ComponentConfig is defined in component_config.h
struct ComponentConfig;

// TODO singleton helper
struct UIStylingDefaults {
  std::map<ComponentType, ComponentConfig> component_configs;
  std::string default_font_name = UIComponent::UNSET_FONT;
  Size default_font_size = pixels(16.f);
  bool enable_grid_snapping = false;

  // Layout stress: every label is built in this pseudo-locale (see
  // pseudo_locale.h). None is the shipping behaviour.
  PseudoLocale pseudo_locale = PseudoLocale::None;

  // Sort draw commands by layer before flushing. Off: collectors already
  // emit in paint order, so a widget's `layer` is otherwise decorative.
  bool sort_draws_by_layer = false;

  // Scaling mode: Proportional (default) or Adaptive (web-like).
  // See docs/30_adaptive_scaling.md for details.
  ScalingMode scaling_mode = ScalingMode::Proportional;

  // Validation configuration for design rule enforcement
  ValidationConfig validation;

  // Out of line in component_config.h: component_configs holds a
  // ComponentConfig by value, and that type is not complete here. A TU
  // that only reads these defaults still needs the config header to link
  // get(), the same way set_component_config has always needed init.
  UIStylingDefaults();
  ~UIStylingDefaults();

  std::string resolved_font_name() const {
    return default_font_name == UIComponent::UNSET_FONT
               ? UIComponent::DEFAULT_FONT
               : default_font_name;
  }

  // Theme configuration methods
  UIStylingDefaults &set_theme_color(Theme::Usage usage, const Color &color) {
    auto &theme_defaults = ThemeDefaults::get();
    theme_defaults.set_theme_color(usage, color);
    return *this;
  }

  UIStylingDefaults &
  set_click_activation_mode(ClickActivationMode activation_mode) {
    auto &theme_defaults = ThemeDefaults::get();
    theme_defaults.set_click_activation_mode(activation_mode);
    return *this;
  }

  // Helper methods for common theme colors
  UIStylingDefaults &set_primary_color(const Color &color) {
    return set_theme_color(Theme::Usage::Primary, color);
  }

  UIStylingDefaults &set_secondary_color(const Color &color) {
    return set_theme_color(Theme::Usage::Secondary, color);
  }

  UIStylingDefaults &set_accent_color(const Color &color) {
    return set_theme_color(Theme::Usage::Accent, color);
  }

  // Font configuration methods
  UIStylingDefaults &set_default_font(const std::string &font_name,
                                      Size font_size) {
    default_font_name = font_name;
    default_font_size = font_size;
    return *this;
  }

  // Float overload for backwards compatibility
  UIStylingDefaults &set_default_font(const std::string &font_name,
                                      float font_size_px) {
    return set_default_font(font_name, pixels(font_size_px));
  }

  // Layout configuration methods
  UIStylingDefaults &set_scaling_mode(ScalingMode mode) {
    scaling_mode = mode;
    return *this;
  }

  UIStylingDefaults &set_grid_snapping(bool enabled) {
    enable_grid_snapping = enabled;
    return *this;
  }

  UIStylingDefaults &set_pseudo_locale(PseudoLocale mode) {
    pseudo_locale = mode;
    return *this;
  }

  // Validation configuration methods
  UIStylingDefaults &set_validation_mode(ValidationMode mode) {
    validation.mode = mode;
    return *this;
  }

  UIStylingDefaults &enable_development_validation() {
    validation.enable_development_mode();
    return *this;
  }

  UIStylingDefaults &enable_strict_validation() {
    validation.enable_strict_mode();
    return *this;
  }

  UIStylingDefaults &enable_tv_safe_validation() {
    validation.enable_tv_safe_mode();
    return *this;
  }

  // Get current validation config (const reference)
  const ValidationConfig &get_validation_config() const { return validation; }

  // Get mutable validation config for direct modification
  ValidationConfig &get_validation_config_mut() { return validation; }

  static UIStylingDefaults &get();

  // Delete copy constructor and assignment operator
  UIStylingDefaults(const UIStylingDefaults &) = delete;
  UIStylingDefaults &operator=(const UIStylingDefaults &) = delete;

  // Set default styling with real ComponentConfig
  UIStylingDefaults &set_component_config(ComponentType component_type,
                                          const ComponentConfig &config);

  // Get real ComponentConfig for a component type
  std::optional<ComponentConfig>
  get_component_config(ComponentType component_type) const;

  // Non-copying lookup, for the per-widget path.
  const ComponentConfig *find_component_config(ComponentType) const;

  // Check if defaults exist for a component type
  bool has_component_defaults(ComponentType component_type) const;

  // Merge component defaults with a config
  ComponentConfig merge_with_defaults(ComponentType component_type,
                                      const ComponentConfig &config) const;

  void merge_with_defaults_into(ComponentType component_type,
                                ComponentConfig &config) const;
};

// Defined here (after UIStylingDefaults) to resolve the forward dependency.
inline bool DefaultSpacing::is_adaptive() {
  return UIStylingDefaults::get().scaling_mode == ScalingMode::Adaptive;
}

template <typename T>
concept HasUIContext = requires(T a) {
  {
    std::is_same_v<T, UIContext<typename decltype(a)::value_type>>
  } -> std::convertible_to<bool>;
};

} // namespace imm

// The Spacing enum used to carry its own screen-percentage values (7.2 / 14.4 /
// 28.8 / 57.6 / 115.2 at 720p) that agreed with DefaultSpacing at no step and
// grew on a different curve, so any layout mixing the two spellings sat
// permanently off-grid. Routing through DefaultSpacing also makes the enum
// mode-aware, which raw screen_pct never was.
inline Size spacing_to_size(Spacing spacing) {
  switch (spacing) {
  case Spacing::xs:
    return imm::DefaultSpacing::tiny();
  case Spacing::sm:
    return imm::DefaultSpacing::small();
  case Spacing::md:
    return imm::DefaultSpacing::medium();
  case Spacing::lg:
    return imm::DefaultSpacing::large();
  case Spacing::xl:
    return imm::DefaultSpacing::xlarge();
  }
  return imm::DefaultSpacing::medium();
}

} // namespace ui

} // namespace afterhours
