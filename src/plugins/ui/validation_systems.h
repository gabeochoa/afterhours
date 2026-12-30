#pragma once

// ============================================================
// UI Validation Plugin
// ============================================================
//
// This is an optional plugin for enforcing design rules at runtime.
// Include this header and call register_validation_systems() to enable.
//
// Usage:
//   #include <afterhours/src/plugins/ui/validation_systems.h>
//
//   // Enable validation in development mode
//   UIStylingDefaults::get().enable_development_validation();
//
//   // Register validation systems after other UI systems
//   ui::validation::register_systems<InputAction>(system_manager);
//
//   // Or register render overlay for visual debugging
//   ui::validation::register_render_systems<InputAction>(system_manager);
//

#include <map>
#include <set>
#include <vector>

#include "../../ecs.h"
#include "../../logging.h"
#include "../autolayout.h"
#include "../window_manager.h"
#include "component_config.h"
#include "components.h"
#include "context.h"
#include "theme.h"
#include "systems.h"
#include "ui_collection.h"
#include "validation_config.h"

namespace afterhours {
namespace ui {
namespace validation {

// ============================================================
// Validation Systems
// ============================================================

// Logs the violation and marks the widget for RenderOverlay.
inline void flag(const ValidationConfig &config, const std::string &rule,
                 const std::string &message, Entity &entity,
                 float severity = 1.f) {
  report_violation(config, rule, message, entity.id, severity);
  if (config.highlight_violations)
    entity.addComponentIfMissing<ValidationViolation>(message, rule, severity);
}

inline std::string name_hint(const Entity &entity) {
  return entity.has<UIComponentDebug>()
             ? fmt::format(" [{}]", entity.get<UIComponentDebug>().name())
             : "";
}

inline std::string comma_separated(const std::vector<std::string> &items) {
  std::string out;
  for (const auto &item : items)
    out += (out.empty() ? "" : ", ") + item;
  return out;
}

inline bool is_shown(const UIComponent &cmp) {
  return cmp.was_rendered_to_screen && !cmp.should_hide;
}

// A rule checked on every shown widget: Check::check(entity, cmp, config).
template <typename Check, bool ValidationConfig::*ENABLED>
struct ValidateTree : System<AutoLayoutRoot, UIComponent> {
  void walk(UIComponent &cmp, const ValidationConfig &config) {
    if (!is_shown(cmp))
      return;
    static_cast<Check *>(this)->check(
        UICollectionHolder::getEntityForIDEnforce(cmp.id), cmp, config);
    for (EntityID child_id : cmp.children)
      walk(AutoLayout::to_cmp_static(child_id), config);
  }

  void for_each_with(Entity &, AutoLayoutRoot &, UIComponent &cmp,
                     float) override {
    const auto &config = imm::UIStylingDefaults::get().get_validation_config();
    if (config.*ENABLED)
      walk(cmp, config);
  }
};

// Clears validation violations from previous frame
struct ClearViolations : System<> {
  bool should_iterate() const override { return false; }

  void once(float) override {
    for (Entity &entity : EntityQuery(UICollectionHolder::get().collection)
                              .whereHasComponent<ValidationViolation>().gen())
      entity.removeComponent<ValidationViolation>();
  }
};

struct ValidateMinTouchTarget : System<> {
  bool should_iterate() const override { return false; }

  void once(float) override {
    const auto &config = imm::UIStylingDefaults::get().get_validation_config();
    if (!config.enforce_min_touch_target || config.mode == ValidationMode::Silent)
      return;

    const auto &resolution = EntityHelper::get_singleton_cmp<
        window_manager::ProvidesCurrentResolution>()->current_resolution;
    const RectangleType screen{0, 0, static_cast<float>(resolution.width),
                               static_cast<float>(resolution.height)};
    for (Entity &entity : EntityQuery(UICollectionHolder::get().collection)
                              .whereHasComponent<UIComponent>().gen()) {
      if (entity.cleanup ||
          !entity.has_any<HasClickListener, HasDragListener>() ||
          entity.has<IgnorePointerEvents>())
        continue;
      const auto &cmp = entity.get<UIComponent>();
      if (!cmp.was_rendered_to_screen || excluded(entity))
        continue;
      const auto rect = ui::detail::intersect_rects(
          ui::detail::hit_rect(entity, cmp), screen);
      if (rect.width <= 0 || rect.height <= 0)
        continue;
      if (rect.width >= config.min_touch_target_size &&
          rect.height >= config.min_touch_target_size)
        continue;
      const auto message = fmt::format("Clickable area {}x{} is below {}x{}",
          rect.width, rect.height, config.min_touch_target_size,
          config.min_touch_target_size);
      flag(config, "MinTouchTarget", message, entity);
    }
  }

private:
  static bool excluded(const Entity &entity) {
    const Entity *current = &entity;
    for (int depth = 0; current && depth < 64; ++depth) {
      if (current->has<ShouldHide>() || is_disabled(*current))
        return true;
      if (!current->has<UIComponent>())
        return false;
      const auto &cmp = current->get<UIComponent>();
      if (cmp.should_hide)
        return true;
      auto parent = UICollectionHolder::getEntityForID(cmp.parent);
      current = parent.valid() ? &parent.asE() : nullptr;
    }
    return false;
  }
};

// Validates that all UI components stay within screen safe area bounds
struct ValidateScreenBounds
    : ValidateTree<ValidateScreenBounds,
                   &ValidationConfig::enforce_screen_bounds> {
  window_manager::Resolution screen;

  void once(float) override {
    if (auto *pcr = EntityHelper::get_singleton_cmp<
            window_manager::ProvidesCurrentResolution>())
      screen = pcr->current_resolution;
  }

  void check(Entity &entity, UIComponent &cmp, const ValidationConfig &config) {
    const float margin = config.safe_area_margin;
    const auto rect = cmp.rect();
    std::string edges;
    if (rect.x < margin)
      edges += "left ";
    if (rect.y < margin)
      edges += "top ";
    if (rect.x + rect.width > screen.width - margin)
      edges += "right ";
    if (rect.y + rect.height > screen.height - margin)
      edges += "bottom ";
    if (edges.empty())
      return;

    flag(config, "ScreenBounds",
         "Component outside safe area (" + edges + ") at (" +
             std::to_string(rect.x) + "," + std::to_string(rect.y) + ") size " +
             std::to_string(rect.width) + "x" + std::to_string(rect.height),
         entity);
  }
};

// Validates that child components stay within their parent bounds
struct ValidateChildContainment : System<AutoLayoutRoot, UIComponent> {

  void validate_containment(UIComponent &cmp, const ValidationConfig &config) {
    if (!is_shown(cmp))
      return;

    const auto parent = cmp.rect();
    for (EntityID child_id : cmp.children) {
      UIComponent &child = AutoLayout::to_cmp_static(child_id);
      if (child.should_hide)
        continue;

      const auto rect = child.rect();
      std::string edges;
      if (rect.x < parent.x)
        edges += "left ";
      if (rect.y < parent.y)
        edges += "top ";
      if (rect.x + rect.width > parent.x + parent.width)
        edges += "right ";
      if (rect.y + rect.height > parent.y + parent.height)
        edges += "bottom ";
      if (!edges.empty())
        flag(config, "ChildContainment",
             "Child overflows parent (" + edges + ") child at (" +
                 std::to_string(rect.x) + "," + std::to_string(rect.y) +
                 ") size " + std::to_string(rect.width) + "x" +
                 std::to_string(rect.height) + ", parent at (" +
                 std::to_string(parent.x) + "," + std::to_string(parent.y) +
                 ") size " + std::to_string(parent.width) + "x" +
                 std::to_string(parent.height),
             UICollectionHolder::getEntityForIDEnforce(child.id), 0.8f);

      validate_containment(child, config);
    }
  }

  void for_each_with(Entity &, AutoLayoutRoot &, UIComponent &cmp,
                     float) override {
    const auto &config = imm::UIStylingDefaults::get().get_validation_config();
    if (config.enforce_child_containment)
      validate_containment(cmp, config);
  }
};

// Validates contrast ratios between text and background colors
struct ValidateComponentContrast : System<UIComponent, HasColor, HasLabel> {
  void for_each_with(Entity &entity, UIComponent &cmp, HasColor &bg,
                     HasLabel &label, float) override {
    const auto &config = imm::UIStylingDefaults::get().get_validation_config();
    if (!config.enforce_contrast_ratio || !is_shown(cmp))
      return;

    const Color text_color = detail::resolve_label_color(
        label, imm::ThemeDefaults::get().get_theme());
    const float ratio = colors::contrast_ratio(text_color, bg.color());
    if (ratio < config.min_contrast_ratio)
      flag(config, "ContrastRatio",
           "Contrast ratio " + std::to_string(ratio) + " below minimum " +
               std::to_string(config.min_contrast_ratio) + " for text: \"" +
               label.label + "\"",
           entity, 0.9f);
  }
};

// Validates minimum font size for readability
struct ValidateMinFontSize : System<UIComponent, HasLabel> {
  float screen_height = 720.f;

  void once(float) override {
    if (auto *pcr = EntityHelper::get_singleton_cmp<
            window_manager::ProvidesCurrentResolution>())
      screen_height = static_cast<float>(pcr->current_resolution.height);
  }

  void for_each_with(Entity &entity, UIComponent &cmp, HasLabel &label,
                     float) override {
    const auto &config = imm::UIStylingDefaults::get().get_validation_config();
    if (!config.enforce_min_font_size || !is_shown(cmp))
      return;

    const float font_size = resolve_font_size(
        cmp.font_size, screen_height, cmp.resolved_scaling_mode,
        imm::ThemeDefaults::get().theme.ui_scale,
        imm::ThemeDefaults::get().theme.text_scale);
    if (font_size < config.min_font_size)
      flag(config, "MinFontSize",
           "Font size " + std::to_string(font_size) + "px below minimum " +
               std::to_string(config.min_font_size) + "px" +
               (label.label.empty()
                    ? name_hint(entity)
                    : " \"" + label.label.substr(0, 40) + "\""),
           entity, 0.6f);
  }
};

// Validates that UI components use resolution-relative sizing (screen_pct,
// h720, percent) instead of fixed pixels. Components using Dim::Pixels for
// their size, padding, margin, or font size won't scale correctly across
// different screen resolutions.
struct ValidateResolutionIndependence
    : ValidateTree<ValidateResolutionIndependence,
                   &ValidationConfig::enforce_resolution_independence> {
  void check(Entity &entity, UIComponent &cmp, const ValidationConfig &config) {
    std::vector<std::string> fields;
    const auto note = [&](const char *field, const Size &size) {
      if (size.dim == Dim::Pixels &&
          size.value > config.resolution_independence_pixel_threshold)
        fields.push_back(field + ("=" + std::to_string(
                                            static_cast<int>(size.value))) +
                         "px");
    };
    note("size.x", cmp.desired[Axis::X]);
    note("size.y", cmp.desired[Axis::Y]);
    note("padding.top", cmp.desired_padding[Axis::top]);
    note("padding.left", cmp.desired_padding[Axis::left]);
    note("padding.bottom", cmp.desired_padding[Axis::bottom]);
    note("padding.right", cmp.desired_padding[Axis::right]);
    note("margin.top", cmp.desired_margin[Axis::top]);
    note("margin.left", cmp.desired_margin[Axis::left]);
    note("margin.bottom", cmp.desired_margin[Axis::bottom]);
    note("margin.right", cmp.desired_margin[Axis::right]);
    note("font_size", cmp.font_size);
    if (!fields.empty())
      flag(config, "ResolutionIndependence",
           "Uses fixed pixels instead of resolution-relative units" +
               name_hint(entity) + ": " + comma_separated(fields) +
               ". Use h720(), screen_pct(), or percent() instead.",
           entity, 0.7f);
  }
};

// Validates that elements don't resolve to zero width or height
// (common with percent(1.0) when parent has no size, or children() with none)
struct ValidateZeroSize
    : ValidateTree<ValidateZeroSize,
                   &ValidationConfig::enforce_zero_size_detection> {
  void check(Entity &entity, UIComponent &cmp, const ValidationConfig &config) {
    const auto rect = cmp.rect();
    std::string dims;
    if (rect.width < 0.5f)
      dims += "width=0 ";
    if (rect.height < 0.5f)
      dims += "height=0 ";
    if (!dims.empty())
      flag(config, "ZeroSize",
           "Element resolved to zero size" + name_hint(entity) + ": " + dims +
               "Check parent has explicit size if using percent(), "
               "or element has children if using children().",
           entity, 0.8f);
  }
};

// Validates that absolute-positioned elements don't have non-zero margins
// (margins on absolute elements act as position offsets, not spacing)
struct ValidateAbsoluteMarginConflict
    : ValidateTree<ValidateAbsoluteMarginConflict,
                   &ValidationConfig::enforce_absolute_margin_conflict> {
  static bool has_nonzero_margin(const UIComponent &cmp) {
    for (auto axis : {Axis::top, Axis::left, Axis::bottom, Axis::right}) {
      if (cmp.desired_margin[axis].value > 0.001f &&
          cmp.desired_margin[axis].dim != Dim::None) {
        return true;
      }
    }
    return false;
  }

  void check(Entity &entity, UIComponent &cmp, const ValidationConfig &config) {
    if (cmp.absolute && has_nonzero_margin(cmp))
      flag(config, "AbsoluteMarginConflict",
           "Absolute element has margins" + name_hint(entity) +
               ". On absolute elements, margins are position offsets "
               "(they don't create spacing). Use with_translate() for "
               "positioning instead.",
           entity, 0.6f);
  }
};

// Validates that elements with labels have a font set
// (font_name != UNSET_FONT, meaning either explicit or default was applied)
struct ValidateLabelHasFont : System<UIComponent, HasLabel> {
  void for_each_with(Entity &entity, UIComponent &cmp, HasLabel &label,
                     float) override {
    const auto &config = imm::UIStylingDefaults::get().get_validation_config();
    if (config.enforce_label_has_font && is_shown(cmp) &&
        cmp.font_name == UIComponent::UNSET_FONT)
      flag(config, "LabelNoFont",
           "Element has label \"" + label.label +
               "\" but no font set. Text may not render. Use .with_font(), "
               "set_default_font(), or ensure font inheritance.",
           entity, 0.9f);
  }
};

// Validates that a roundness fraction did not scale into an absurd radius.
// radius_px is exempt: a caller who said px got what they asked for.
struct ValidateCornerRadiusScale : System<AutoLayoutRoot, UIComponent> {

  void validate_element(UIComponent &cmp, const ValidationConfig &config) {
    if (!is_shown(cmp)) return;
    OptEntity opt_ent = UICollectionHolder::getEntityForID(cmp.id);
    if (!opt_ent.valid()) return;
    Entity &ent = opt_ent.asE();
    if (!ent.has<HasRoundedCorners>()) return;
    const auto &corners = ent.get<HasRoundedCorners>();
    if (corners.radius_px.has_value() || !corners.get().any()) return;

    // A roundness at the top of the range says "circle" or "pill", which
    // is intent, not an accident of size. The ambiguous values are the
    // ones in the middle, where the author picked a look and got a
    // different number of pixels on every element it landed on.
    const bool asked_for_a_pill = corners.roundness >= 0.95f;
    if (asked_for_a_pill) return;

    const auto rect = cmp.rect();
    const float shorter = std::min(rect.width, rect.height);
    const float radius = corners.roundness * 0.5f * shorter;
    if (!(radius > config.max_corner_radius_px)) return;

    std::string msg = fmt::format(
        "Corner radius resolved to {:.0f}px on a {:.0f}x{:.0f} "
        "element{}. roundness {:.2f} is a fraction of the short side, so "
        "it grows with the element. Say with_corner_radius(px), or "
        "with_corner_radius(0) if this is a full-bleed backdrop.",
        radius, rect.width, rect.height, name_hint(ent), corners.roundness);

    flag(config, "CornerRadiusScale", msg, ent, 0.5f);
  }

  void validate_radius(UIComponent &cmp, const ValidationConfig &config) {
    validate_element(cmp, config);
    for (EntityID child_id : cmp.children)
      validate_radius(AutoLayout::to_cmp_static(child_id), config);
  }

  void for_each_with(Entity &, AutoLayoutRoot &, UIComponent &cmp,
                     float) override {
    const auto &config = imm::UIStylingDefaults::get().get_validation_config();
    if (config.enforce_corner_radius_scale)
      validate_radius(cmp, config);
  }
};

// Validates that computed margins and padding follow 4/8/16 spacing rhythm
struct ValidateSpacingRhythm
    : ValidateTree<ValidateSpacingRhythm,
                   &ValidationConfig::enforce_spacing_rhythm> {
  void check(Entity &entity, UIComponent &cmp, const ValidationConfig &config) {
    std::vector<std::string> fields;
    const auto note = [&](const char *field, float value) {
      if (value > 0.001f && !is_valid_spacing(value))
        fields.push_back(
            field + ("=" + std::to_string(static_cast<int>(value))) + "px");
    };
    note("margin.top", cmp.computed_margin[Axis::top]);
    note("margin.left", cmp.computed_margin[Axis::left]);
    note("margin.bottom", cmp.computed_margin[Axis::bottom]);
    note("margin.right", cmp.computed_margin[Axis::right]);
    note("padding.top", cmp.computed_padd[Axis::top]);
    note("padding.left", cmp.computed_padd[Axis::left]);
    note("padding.bottom", cmp.computed_padd[Axis::bottom]);
    note("padding.right", cmp.computed_padd[Axis::right]);
    if (!fields.empty())
      flag(config, "SpacingRhythm",
           "Spacing not on 4px rhythm" + name_hint(entity) + ": " +
               comma_separated(fields) +
               ". Use multiples of 4 (4, 8, 12, 16, 24, 32).",
           entity, 0.4f);
  }
};

// Validates that computed positions are pixel-aligned (no fractional pixels)
// to prevent blurry rendering on non-retina displays
struct ValidatePixelAlignment
    : ValidateTree<ValidatePixelAlignment,
                   &ValidationConfig::enforce_pixel_alignment> {
  void check(Entity &entity, UIComponent &cmp, const ValidationConfig &config) {
    const auto rect = cmp.rect();
    if (is_pixel_aligned(rect.x) && is_pixel_aligned(rect.y))
      return;
    flag(config, "PixelAlignment",
         "Element not pixel-aligned" + name_hint(entity) + " at (" +
             std::to_string(rect.x) + ", " + std::to_string(rect.y) +
             "). Fractional positions cause blurry rendering.",
         entity, 0.3f);
  }
};

// ============================================================
// Validation Render Overlay
// ============================================================

// Renders visual indicators for validation violations
// Should be registered after RenderImm to draw on top
template <typename InputAction>
struct RenderOverlay : System<UIContext<InputAction>> {
  RenderOverlay() : System<UIContext<InputAction>>() {}

  virtual void for_each_with(Entity &, UIContext<InputAction> &,
                             float) override {
    auto &styling_defaults = imm::UIStylingDefaults::get();
    const auto &config = styling_defaults.get_validation_config();

    // Only render if highlight_violations is enabled
    if (!config.highlight_violations)
      return;

    const auto &resolution = EntityHelper::get_singleton_cmp<
        window_manager::ProvidesCurrentResolution>()->current_resolution;
    const RectangleType screen{0, 0, static_cast<float>(resolution.width),
                               static_cast<float>(resolution.height)};

    // Find all entities with validation violations
    auto violations =
        EntityQuery(UICollectionHolder::get().collection)
            .whereHasComponent<ValidationViolation>().gen();

    for (Entity &entity : violations) {
      if (!entity.has<UIComponent>())
        continue;

      const UIComponent &cmp = entity.get<UIComponent>();
      if (!cmp.was_rendered_to_screen || cmp.should_hide)
        continue;

      const ValidationViolation &violation = entity.get<ValidationViolation>();
      const RectangleType rect = ui::detail::intersect_rects(
          ui::detail::hit_rect(entity, cmp), screen);
      if (rect.width <= 0 || rect.height <= 0)
        continue;

      // Color based on severity (red for critical, orange for medium, yellow
      // for low)
      Color border_color;
      if (violation.severity >= 0.8f) {
        border_color = Color{255, 0, 0, 200}; // Red for critical
      } else if (violation.severity >= 0.5f) {
        border_color = Color{255, 165, 0, 200}; // Orange for medium
      } else {
        border_color = Color{255, 255, 0, 200}; // Yellow for low
      }

      // Draw a thick border around the violating element
      float thickness = 3.0f;

      // Top edge
      draw_rectangle(RectangleType{rect.x - thickness, rect.y - thickness,
                                   rect.width + thickness * 2, thickness},
                     border_color);
      // Bottom edge
      draw_rectangle(RectangleType{rect.x - thickness, rect.y + rect.height,
                                   rect.width + thickness * 2, thickness},
                     border_color);
      // Left edge
      draw_rectangle(
          RectangleType{rect.x - thickness, rect.y, thickness, rect.height},
          border_color);
      // Right edge
      draw_rectangle(
          RectangleType{rect.x + rect.width, rect.y, thickness, rect.height},
          border_color);

      // Draw a small indicator showing severity
      float indicator_size = 16.0f;
      Color indicator_bg = colors::opacity_pct(border_color, 0.8f);
      draw_rectangle(RectangleType{rect.x - thickness, rect.y - thickness,
                                   indicator_size, indicator_size},
                     indicator_bg);
    }
  }
};

// ============================================================
// System Registration Helpers
// ============================================================

// Register validation update systems
// Call this after register_after_ui_updates()
static void register_update_systems(SystemManager &sm) {
  // Clear previous frame's violations first
  sm.register_update_system(std::make_unique<ClearViolations>());
  sm.register_update_system(std::make_unique<ValidateMinTouchTarget>());

  // Run validation checks (these only do work if enabled in ValidationConfig)
  sm.register_update_system(std::make_unique<ValidateScreenBounds>());
  sm.register_update_system(std::make_unique<ValidateChildContainment>());
  sm.register_update_system(std::make_unique<ValidateComponentContrast>());
  sm.register_update_system(std::make_unique<ValidateMinFontSize>());
  sm.register_update_system(std::make_unique<ValidateResolutionIndependence>());
  sm.register_update_system(std::make_unique<ValidateZeroSize>());
  sm.register_update_system(std::make_unique<ValidateAbsoluteMarginConflict>());
  sm.register_update_system(std::make_unique<ValidateLabelHasFont>());
  sm.register_update_system(std::make_unique<ValidateCornerRadiusScale>());
  sm.register_update_system(std::make_unique<ValidateSpacingRhythm>());
  sm.register_update_system(std::make_unique<ValidatePixelAlignment>());
}

// Register validation render overlay
// Call this after registering main render systems
template <typename InputAction>
static void register_render_overlay(SystemManager &sm) {
  sm.register_render_system(std::make_unique<RenderOverlay<InputAction>>());
}

template <typename InputAction>
static void register_systems(SystemManager &sm) {
  register_update_systems(sm);
  register_render_overlay<InputAction>(sm);
}

} // namespace validation
} // namespace ui
} // namespace afterhours
