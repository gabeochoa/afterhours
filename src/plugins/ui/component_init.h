#pragma once

#include "tooltip.h"

#include <algorithm>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_set>

#include "../../ecs.h"
#include "../color.h"
#include "../texture_manager.h"
#include "../window_manager.h"
#include "accessibility.h"
#include "arabic_shaping.h"
#include "component_config.h"
#include "components.h"
#include "context.h"
#include "selectable_text.h"
#include "entity_management.h"
#include "fmt/format.h"

namespace afterhours {

namespace ui {

// Definition of UIContext::styling_defaults() (declared in context.h)
template <typename InputAction>
imm::UIStylingDefaults &UIContext<InputAction>::styling_defaults() {
  return imm::UIStylingDefaults::get();
}

namespace imm {

// Implementation of UIStylingDefaults methods that depend on ComponentConfig
inline UIStylingDefaults &
UIStylingDefaults::set_component_config(ComponentType component_type,
                                        const ComponentConfig &config) {
  component_configs[component_type] = config;
  return *this;
}

// The optional-returning version below copies a whole ComponentConfig, three
// strings and a vector, every time a widget asks for its type's defaults.
inline const ComponentConfig *
UIStylingDefaults::find_component_config(ComponentType component_type) const {
  auto it = component_configs.find(component_type);
  return it != component_configs.end() ? &it->second : nullptr;
}

inline std::optional<ComponentConfig>
UIStylingDefaults::get_component_config(ComponentType component_type) const {
  auto it = component_configs.find(component_type);
  if (it != component_configs.end()) {
    return it->second;
  }
  return std::nullopt;
}

inline bool
UIStylingDefaults::has_component_defaults(ComponentType component_type) const {
  return component_configs.find(component_type) != component_configs.end();
}

inline void UIStylingDefaults::merge_with_defaults_into(
    ComponentType component_type, ComponentConfig &config) const {
  const ComponentConfig *defaults = find_component_config(component_type);

  if (config.font_name == UIComponent::UNSET_FONT &&
      default_font_name != UIComponent::UNSET_FONT) {
    config.font_name = default_font_name;
  }

  // Apply default font size only if the user didn't explicitly set one
  // (via with_font_size, with_font_tier, or with_font)
  if (config.font_size_is_default &&
      default_font_name != UIComponent::UNSET_FONT) {
    config.font_size = default_font_size;
  }

  if (defaults) {
    ComponentConfig merged = defaults->apply_overrides(config);
    config = std::move(merged);
  }
}

inline ComponentConfig
UIStylingDefaults::merge_with_defaults(ComponentType component_type,
                                       const ComponentConfig &config) const {
  ComponentConfig result = config;
  merge_with_defaults_into(component_type, result);
  return result;
}

namespace detail {

// RTL mirroring (RtlWords pseudo-locale): the start side is the right.
// Per-unit motion configs are exempt, like the text transform: their
// spans and layout index into the original string and direction.
inline bool rtl_mirroring(const ComponentConfig &config) {
  return !config.unit_motion.has_value() && !config.pseudo_locale_exempt &&
         UIStylingDefaults::get().pseudo_locale == PseudoLocale::RtlWords;
}

enum struct OwnLabelPlace { Start, Center, End };
inline OwnLabelPlace justify_place(JustifyContent j) {
  return j == JustifyContent::Center || j == JustifyContent::SpaceAround
             ? OwnLabelPlace::Center
         : j == JustifyContent::FlexEnd ? OwnLabelPlace::End
                                         : OwnLabelPlace::Start;
}
inline OwnLabelPlace align_place(AlignItems a) {
  return a == AlignItems::Center    ? OwnLabelPlace::Center
         : a == AlignItems::FlexEnd ? OwnLabelPlace::End
                                    : OwnLabelPlace::Start;
}
inline TextAlignment own_label_horizontal(const ComponentConfig &config) {
  const auto p = config.flex_direction == FlexDirection::Row
                     ? justify_place(config.justify_content)
                     : align_place(config.align_items);
  TextAlignment out = p == OwnLabelPlace::Center ? TextAlignment::Center
                      : p == OwnLabelPlace::End  ? TextAlignment::Right
                                                 : TextAlignment::Left;
  if (rtl_mirroring(config) && out != TextAlignment::Center)
    out = out == TextAlignment::Left ? TextAlignment::Right
                                      : TextAlignment::Left;
  return out;
}
inline VerticalAlignment own_label_vertical(const ComponentConfig &config) {
  const auto p = config.flex_direction == FlexDirection::Row
                     ? align_place(config.align_items)
                     : justify_place(config.justify_content);
  return p == OwnLabelPlace::Center ? VerticalAlignment::Middle
         : p == OwnLabelPlace::End  ? VerticalAlignment::Bottom
                                    : VerticalAlignment::Top;
}

inline void overwrite_defaults(HasUIContext auto &ctx,
                               ComponentConfig &config,
                               ComponentType component_type,
                               bool enable_color = false) {
  auto &styling_defaults = UIStylingDefaults::get();

  if (!config.is_internal) {
    // Always merge with defaults to apply global default font/size,
    // even if no per-component-type defaults are registered.
    styling_defaults.merge_with_defaults_into(component_type, config);
  }

  config.with_internal(true);

  // The frame art covers the rect's edges, so a label has to be inset past it
  // or it renders underneath the border rather than inside the panel.
  if (config.nine_slice_config.has_value() && !config.text_inset.has_value()) {
    const NineSliceBorder &ns = config.nine_slice_config.value();
    config.with_text_inset((float)std::max(ns.left, ns.right),
                           (float)std::max(ns.top, ns.bottom));
  }

  // Button-specific defaults
  if (component_type == ComponentType::Button) {
    // Default size: 120x44 at 720p (44px height is touch target minimum)
    if (config.size.is_default) {
      config.with_size(ComponentSize{w1280(120), h720(44)});
    }
    // Default padding: Spacing::sm
    bool padding_is_default = !config.padding_explicitly_set &&
                              config.padding.top.dim == Dim::None &&
                              config.padding.left.dim == Dim::None &&
                              config.padding.bottom.dim == Dim::None &&
                              config.padding.right.dim == Dim::None;
    if (padding_is_default) {
      config.with_padding(Spacing::sm);
      config.padding_is_default = true;
    }
  }

  if (enable_color && config.color_usage == Theme::Usage::Default)
    config.with_color_usage(Theme::Usage::Primary);

  // A control centres its own label; a Div is a text container and reads left.
  // Centring both made every unaligned list row and table cell centre itself,
  // so a column of eight had eight left edges. In the RtlWords pseudo-locale
  // only the Div default flips, to the right where an RTL run starts: a
  // centred control label is centred in any direction, and flipping it
  // pushed it against the right edge until it clipped.
  if (component_type == ComponentType::Div) {
    if (config.label_alignment == TextAlignment::None)
      config.with_alignment(own_label_horizontal(config));
    if (!config.has_label_vertical_override())
      config.label_vertical = own_label_vertical(config);
  } else if (config.label_alignment == TextAlignment::None) {
    config.with_alignment(TextAlignment::Center);
  }

  if (!config.rounded_corners.has_value()) {
    config.with_rounded_corners(ctx.theme.rounded_corners);
  }
  // Precedence: caller px > caller roundness > theme px > theme roundness.
  // The theme's pixel radius must not reach a caller who asked for a fraction,
  // because radius_px wins in resolve_roundness -- filling both in
  // unconditionally would let a theme default silently beat with_roundness().
  const bool caller_chose_a_fraction = config.roundness.has_value();
  if (!config.roundness.has_value()) {
    config.roundness = ctx.theme.roundness;
  }
  if (!config.corner_radius.has_value() && !caller_chose_a_fraction) {
    config.corner_radius = ctx.theme.corner_radius;
  }
  if (!config.segments.has_value()) {
    config.segments = ctx.theme.segments;
  }
}

inline AccessibleRole default_accessible_role(ComponentType type) {
  switch (type) {
  case ComponentType::Button: return AccessibleRole::Button;
  case ComponentType::Slider: return AccessibleRole::Slider;
  case ComponentType::Checkbox:
  case ComponentType::CheckboxNoLabel: return AccessibleRole::Checkbox;
  case ComponentType::ToggleSwitch: return AccessibleRole::Switch;
  case ComponentType::Dropdown: return AccessibleRole::Dropdown;
  case ComponentType::Stepper: return AccessibleRole::Stepper;
  case ComponentType::Rating: return AccessibleRole::Slider;
  case ComponentType::TextInput: return AccessibleRole::TextInput;
  case ComponentType::CircularProgress: return AccessibleRole::ProgressBar;
  case ComponentType::Image: return AccessibleRole::Image;
  case ComponentType::SegmentedControl: return AccessibleRole::Tab;
  case ComponentType::ButtonGroup:
  case ComponentType::Div:
  case ComponentType::Pagination:
  case ComponentType::NavigationBar:
  case ComponentType::CheckboxGroup:
  case ComponentType::Separator:
  case ComponentType::TabContainer:
  case ComponentType::DecorativeFrame:
  case ComponentType::Tray: return AccessibleRole::None;
  case ComponentType::Alert: return AccessibleRole::Text;
  }
  return AccessibleRole::None;
}

inline void apply_accessibility(Entity &entity, const ComponentConfig &config,
                                AccessibleRole fallback_role,
                                std::string_view label_for_name = "",
                                std::string_view value = "") {
  HasAccessibility resolved;
  resolved.role = config.accessible.role != AccessibleRole::None
                      ? config.accessible.role
                      : fallback_role;
  resolved.name = resolve_accessible_name(
      config.accessible.name,
      label_for_name.empty() ? std::string_view(config.label)
                             : label_for_name,
      config.tooltip_text);
  resolved.value = !config.accessible.value.empty()
                       ? config.accessible.value
                       : std::string(value);
  resolved.description = config.accessible.description;
  if (resolved.description.empty() &&
      !accessible_is_blank(config.accessible.name) &&
      !accessible_is_blank(config.tooltip_text) &&
      config.tooltip_text != resolved.name)
    resolved.description = config.tooltip_text;
  if (auto *ha =
          entity.toggleComponent<HasAccessibility>(!resolved.empty())) {
    ha->role = resolved.role;
    ha->name = resolved.name;
    ha->value = resolved.value;
    ha->description = resolved.description;
  }
}

inline void apply_flags(Entity &entity, const ComponentConfig &config) {
  entity.toggleTag(UITag::DrawOnly, config.draw_only);
  entity.get<UIComponent>().skip_when_tabbing =
      config.skip_when_tabbing || config.draw_only;
  entity.get<UIComponent>().focus_ring_offset = config.focus_ring_offset;
  entity.get<UIComponent>().focus_ring_thickness = config.focus_ring_thickness;
  if (config.consumes_directional_input)
    entity.addComponentIfMissing<ConsumesDirectionalInput>();
  entity.toggleComponent<FocusScope>(config.focus_scope);
  entity.toggleComponent<IgnorePointerEvents>(config.ignore_pointer_events);
  entity.toggleComponent<Inert>(config.inert);
  entity.toggleComponent<DoesNotTakeFocus>(!config.takes_focus);
  entity.toggleComponent<Hoverable>(config.hoverable);
  entity.get<UIComponent>().skip_grid_snap = config.skip_grid_snap;
  entity.toggleComponent<SelectOnFocus>(config.select_on_focus);
  entity.toggleComponent<HasClickActivationMode>(
      config.has_click_activation_override(), config.click_activation);
  if (auto *hs = entity.toggleComponent<HasShortcuts>(
          !config.shortcuts.empty(), config.shortcuts)) {
    hs->bindings = config.shortcuts;
  }
  entity.toggleComponent<IsDisabled>(config.disabled);
  entity.toggleComponent<ShouldHide>(config.hidden);
}

inline void apply_layout(Entity &entity, const ComponentConfig &config) {
  auto &cmp = entity.get<UIComponent>();
  if (cmp.desired[Axis::X].dim != config.size.x_axis.dim ||
      cmp.desired[Axis::X].value != config.size.x_axis.value ||
      cmp.desired[Axis::Y].dim != config.size.y_axis.dim ||
      cmp.desired[Axis::Y].value != config.size.y_axis.value)
    cmp.size_dirty = true;
  // Mirrored on copies: writing a swap back into the config would swap
  // again for a caller who reuses one config across frames.
  Padding padding = config.padding;
  Margin margin = config.margin;
  const bool mirrored = rtl_mirroring(config);
  if (mirrored) {
    std::swap(padding.left, padding.right);
    std::swap(margin.left, margin.right);
  }
  cmp.flex_row_reversed =
      mirrored && config.flex_direction == FlexDirection::Row;
  cmp.rtl_mirrored = mirrored;
  cmp.set_desired_width(config.size.x_axis)
      .set_desired_height(config.size.y_axis)
      .set_min_width(config.min_width)
      .set_max_width(config.max_width)
      .set_min_height(config.min_height)
      .set_max_height(config.max_height)
      .set_desired_padding(padding)
      .set_desired_margin(margin)
      .set_justify_content(config.justify_content)
      .set_align_items(config.align_items)
      .set_self_align(config.self_align)
      .set_flex_wrap(config.flex_wrap)
      .set_debug_wrap(config.debug_wrap)
      .set_flex_direction(config.flex_direction);
  entity.get<UIComponent>().padding_is_default = config.padding_is_default;
  entity.get<UIComponent>().desired_gap = config.flex_gap;

  if (config.is_absolute)
    entity.get<UIComponent>().make_absolute();
  entity.get<UIComponent>().absolute_anchor = config.absolute_anchor;
}

// Resolve the ScalingMode cascade: component > screen > app default.
// Called during component initialization to stamp the resolved mode onto
// the UIComponent so the autolayout system can read it without context.
template <typename InputAction>
inline void resolve_scaling_mode(Entity &entity,
                                 const UIContext<InputAction> &ctx,
                                 const ComponentConfig &config) {
  ScalingMode mode = imm::UIStylingDefaults::get().scaling_mode; // app default
  if (ctx.scaling_mode.has_value())
    mode = ctx.scaling_mode.value(); // screen override
  if (config.scaling_mode.has_value())
    mode = config.scaling_mode.value(); // component override
  entity.get<UIComponent>().resolved_scaling_mode = mode;
}

inline void apply_label(HasUIContext auto &ctx, Entity &entity,
                        const ComponentConfig &config) {
  // An empty label CLEARS an existing one rather than being ignored: the tree
  // is rebuilt every frame, so a widget whose text went away this frame must
  // not keep rendering last frame's. Only skips when there is nothing to clear.
  // Pseudo-locale stress (UIStylingDefaults::pseudo_locale): the label is
  // built from the transformed text, so measurement and wrapping stress
  // with it. The config keeps the original, so the mode is reversible by
  // flipping the setting. Per-unit motion labels are exempt: their spans
  // index into the original string.
  const PseudoLocale pseudo =
      config.unit_motion.has_value() || config.pseudo_locale_exempt
          ? PseudoLocale::None
          : UIStylingDefaults::get().pseudo_locale;
  if (auto *tip = entity.toggleComponent<ui::HasTooltip>(
          !config.tooltip_text.empty(),
          pseudo_localize(config.tooltip_text, pseudo), config.tooltip_delay,
          config.tooltip_placement, config.tooltip_font_size,
          config.tooltip_padding, config.tooltip_gap)) {
    tip->text = pseudo_localize(config.tooltip_text, pseudo);
    tip->delay = config.tooltip_delay;
    tip->placement = config.tooltip_placement;
    tip->font_size = config.tooltip_font_size;
    tip->padding = config.tooltip_padding;
    tip->gap = config.tooltip_gap;
  }

  if (config.label.empty() && !entity.has<ui::HasLabel>())
    return;
  const std::string localized_label = pseudo_localize(config.label, pseudo);
  const int localized_underline = pseudo_localize_underline_index(
      config.label, config.label_underline_index,
      config.label_underline_length, pseudo);
  auto &lbl = entity.addComponentIfMissing<ui::HasLabel>(localized_label,
                                                         config.disabled);
  lbl.set_label(localized_label)
      .set_disabled(config.disabled)
      .set_alignment(config.label_alignment)
      .set_vertical(config.label_vertical)
      .set_text_overflow(config.text_overflow)
      .set_letter_spacing(config.letter_spacing.value_or(0.f))
      .set_text_inset(config.text_inset)
      .set_line_height(config.text_area_line_height)
      .set_underline_index(localized_underline,
                           localized_underline >= 0
                               ? config.label_underline_length
                               : 0)
      .set_spans(pseudo_localize_spans(config.styled_label, pseudo));
  lbl.text_x_offset = config.text_x_offset;
  lbl.text_y_offset = config.text_y_offset;

  // Set explicit text color if specified via with_text_color()
  if (config.text_color_usage == Theme::Usage::Custom &&
      config.custom_text_color.has_value()) {
    lbl.set_explicit_text_color(config.custom_text_color.value());
  } else if (Theme::is_valid(config.text_color_usage)) {
    lbl.set_explicit_text_color(
        ctx.theme.from_usage(config.text_color_usage, config.disabled));
  } else {
    lbl.clear_explicit_text_color();
  }

  // Tokens become runs here, where the colour is resolved and the
  // pseudo-locale has already had its say, so a doubled or mirrored
  // sentence carries its watermelons with it.
  if (config.rich_label) {
    auto spans = parse_inline_text(
        lbl.label, lbl.explicit_text_color.value_or(ctx.theme.font));
    std::string joined;
    for (const auto &span : spans) joined += span.text;
    spans = shape_spans(spans);
    joined.clear();
    for (const auto &span : spans) joined += span.text;
    lbl.set_label(joined);
    lbl.set_spans(std::move(spans));
  } else if (contains_arabic(lbl.label)) {
    if (lbl.spans.empty())
      lbl.set_label(shape_arabic(lbl.label));
    else {
      auto spans = shape_spans(lbl.spans);
      std::string joined;
      for (const auto &span : spans) joined += span.text;
      lbl.set_label(joined);
      lbl.set_spans(std::move(spans));
    }
  }

  // Set background_hint for auto-contrast text color (Garnish integration)
  // Note: Check config directly since HasColor is added later in apply_config()
  if (config.auto_text_color) {
    if (config.gradient.has_value()) {
      // The gradient is the fill the text sits on (it wins over a custom
      // background in both renderers), so it seeds the hint too.
      lbl.set_background_hint(gradient_background_hint(*config.gradient));
    } else if (config.color_usage == Theme::Usage::Custom &&
               config.custom_color.has_value()) {
      lbl.set_background_hint(config.custom_color.value());
    } else if (Theme::is_valid(config.color_usage)) {
      lbl.set_background_hint(ctx.theme.from_usage(config.color_usage));
    } else {
      lbl.set_background_hint(ctx.theme.background);
    }
  } else {
    lbl.clear_background_hint();
  }

  // Set text stroke if configured
  if (config.has_text_stroke()) {
    lbl.set_text_stroke(config.text_stroke_config.value());
  } else {
    lbl.clear_text_stroke();
  }

  // Set text shadow if configured
  if (config.has_text_shadow()) {
    lbl.set_text_shadow(config.text_shadow_config.value());
  } else {
    lbl.clear_text_shadow();
  }
  // Always, including back to none: the tree is rebuilt every frame, so a
  // label that dropped its squeeze this frame must stop measuring squeezed.
  lbl.set_text_effects(config.text_effects_config.value_or(TextEffects{}));
  if (auto *st = entity.toggleComponent<HasTextUnitMotion>(
          config.unit_motion.has_value())) {
    st->cfg = *config.unit_motion;
    update_text_units(entity, config.label);
  }

  if (entity.toggleComponent<HasSelectableText>(config.text_selectable) &&
      !config.cursor_type.has_value())
    entity.addComponentIfMissing<HasCursor>(CursorType::Text);
}

struct ConfiguredTexture : BaseComponent {};

inline void apply_texture(Entity &entity, const ComponentConfig &config) {
  if (!config.texture_config.has_value()) {
    if (!entity.has<ConfiguredTexture>()) return;
    entity.toggleComponent<texture_manager::HasTexture>(false);
    entity.removeComponent<ConfiguredTexture>();
    return;
  }
  entity.addComponentIfMissing<ConfiguredTexture>();
  const TextureConfig &conf = config.texture_config.value();
  auto *ht = entity.toggleComponent<texture_manager::HasTexture>(
      true, conf.texture, conf.alignment);
  ht->texture = conf.texture;
  ht->alignment = conf.alignment;
}

inline void apply_shadow(Entity &entity, const ComponentConfig &config) {
  if (auto *hs = entity.toggleComponent<HasShadow>(config.has_shadow()))
    hs->shadow = config.shadow_config.value();
}

inline void apply_glow(Entity &entity, const ComponentConfig &config) {
  if (auto *hg = entity.toggleComponent<HasGlow>(config.has_glow()))
    hg->glow = config.glow_config.value();
}

inline void apply_border(Entity &entity, const ComponentConfig &config) {
  if (auto *hb = entity.toggleComponent<HasBorder>(config.has_border()))
    hb->border = config.border_config.value();
}

inline void apply_bevel(Entity &entity, const ComponentConfig &config) {
  entity.toggleComponent<HasBevelBorder>(
      config.has_bevel(),
      config.has_bevel() ? config.bevel_config.value() : BevelBorder{});
}

inline void apply_gradient_line(Entity &entity, const ComponentConfig &config) {
  if (auto *g = entity.toggleComponent<HasGradient>(config.gradient.has_value()))
    static_cast<GradientFill &>(*g) = *config.gradient;
  if (auto *l = entity.toggleComponent<HasLine>(!config.lines.empty()))
    l->lines = config.lines;
}

inline void apply_on_draw(Entity &entity, const ComponentConfig &config) {
  if (auto *hod = entity.toggleComponent<HasOnDraw>(
          config.on_draw_bg || config.on_draw_fg || config.on_draw_over)) {
    hod->bg = config.on_draw_bg;
    hod->fg = config.on_draw_fg;
    hod->over = config.on_draw_over;
  }
}

inline void apply_render_layer(HasUIContext auto &ctx, Entity &entity,
                               Entity &parent, const ComponentConfig &config) {
  const int parent_layer = parent.get<UIComponent>().render_layer;
  // An offset is relative to the parent; otherwise inherit, so a child is at
  // least on its parent's layer.
  int layer = config.render_layer_offset != 0
                  ? parent_layer + config.render_layer_offset
                  : std::max(config.render_layer, parent_layer);
  // Above siblings for paint/hit; explicit higher wins.
  if (config.has_sticky())
    layer = std::max(layer, parent_layer + 1);
  entity.get<UIComponent>().render_layer = layer;
  ctx.queue_render(RenderInfo{entity.id, layer});
}

inline void apply_nine_slice(Entity &entity, const ComponentConfig &config) {
  if (auto *hn =
          entity.toggleComponent<HasNineSliceBorder>(config.has_nine_slice()))
    hn->nine_slice = config.nine_slice_config.value();
}

// Most of this already behaves as an overlay: every field guards on has_value()
// or a sentinel, so an unset one is skipped. A few branches instead force a
// reset, which is what stops a reused entity keeping last frame's state. Pass
// overlay=true to skip those and apply only what the config explicitly
// set — see apply_restyle().
inline void apply_visuals(HasUIContext auto &ctx, Entity &entity,
                          const ComponentConfig &config, bool overlay = false) {
  if (config.rounded_corners.has_value()) {
    // An empty mask is a setting, not an absence: disable_rounded_corners()
    // on a widget that was rounded last frame, or in a restyle, has to take
    // the corners away rather than leave the old component painting them.
    if (config.rounded_corners.value().any()) {
      entity.addComponentIfMissing<HasRoundedCorners>()
          .set(config.rounded_corners.value())
          .set_roundness(config.roundness.value_or(0.5f))
          .set_radius_px(config.corner_radius)
          .set_segments(config.segments.value_or(8));
    } else {
      entity.toggleComponent<HasRoundedCorners>(false);
    }
  }

  // Scroll implies clipping, so both Scroll and Hidden add HasClipChildren.
  // Auto does NOT add HasClipChildren — clipping is dynamic based on content
  // size.
  {
    bool needs_clip = config.clip_children ||
                      config.overflow_x == Overflow::Hidden ||
                      config.overflow_x == Overflow::Scroll ||
                      config.overflow_y == Overflow::Hidden ||
                      config.overflow_y == Overflow::Scroll;
    if (needs_clip) {
      entity.toggleComponent<HasClipChildren>(true);
    } else if (!overlay) {
      entity.toggleComponent<HasClipChildren>(false);
    }

    bool needs_scroll = config.overflow_x == Overflow::Scroll ||
                        config.overflow_y == Overflow::Scroll ||
                        config.overflow_x == Overflow::Auto ||
                        config.overflow_y == Overflow::Auto;
    if (needs_scroll) {
      auto &sv = entity.addComponentIfMissing<HasScrollView>();
      sv.config_owned = true;
      sv.horizontal_enabled = (config.overflow_x == Overflow::Scroll ||
                               config.overflow_x == Overflow::Auto);
      sv.vertical_enabled = (config.overflow_y == Overflow::Scroll ||
                             config.overflow_y == Overflow::Auto);
      sv.auto_overflow = (config.overflow_x == Overflow::Auto ||
                          config.overflow_y == Overflow::Auto);
      sv.scrollbar_gutter = config.scrollbar_gutter;
    } else if (entity.has<HasScrollView>() &&
               entity.get<HasScrollView>().config_owned) {
      entity.removeComponentIfExists<HasScrollView>();
    }
  }

  // Overlay with no edge leaves existing sticky.
  if (config.has_sticky()) {
    auto *st = entity.toggleComponent<HasSticky>(true);
    st->top = config.sticky_top;
    st->bottom = config.sticky_bottom;
    st->left = config.sticky_left;
    st->right = config.sticky_right;
    st->top_offset = config.sticky_top_offset;
    st->bottom_offset = config.sticky_bottom_offset;
    st->left_offset = config.sticky_left_offset;
    st->right_offset = config.sticky_right_offset;
  } else if (!overlay) {
    entity.toggleComponent<HasSticky>(false);
  }

  if (config.draggable_children) {
    entity.enableTag(DragTag::Group);
  }

  // An explicit size counts even with no font name: enable_font is the only
  // thing that copies font_size across, so gating on the name silently
  // dropped with_font_size() and switched off wrapping.
  if (config.font_name != UIComponent::UNSET_FONT ||
      config.font_size_explicitly_set) {
    entity.get<UIComponent>().enable_font(config.font_name, config.font_size,
                                          config.font_size_explicitly_set,
                                          config.font_weight);
  }

  if (Theme::is_valid(config.color_usage)) {
    entity.addComponentIfMissing<HasColor>(
        ctx.theme.from_usage(config.color_usage, config.disabled));
    entity.get<HasColor>().set(
        ctx.theme.from_usage(config.color_usage, config.disabled));
  } else if (config.color_usage == Theme::Usage::Custom) {
    if (config.custom_color.has_value()) {
      // Dim like the theme branch above; without it disabled looked enabled.
      const Color custom =
          config.disabled ? ctx.theme.disabled_variant(config.custom_color.value())
                          : config.custom_color.value();
      entity.addComponentIfMissing<HasColor>(custom);
      entity.get<HasColor>().set(custom);
    } else {
      entity.addComponentIfMissing<HasColor>(colors::UI_PINK);
      entity.get<HasColor>().set(colors::UI_PINK);
    }
  } else if (config.color_usage == Theme::Usage::None ||
             (!overlay && config.color_usage == Theme::Usage::Default)) {
    // Auto-add transparent background for elements that don't specify
    // a color, so child divs don't retain stale backgrounds.
    entity.addComponentIfMissing<HasColor>(colors::transparent());
    entity.get<HasColor>().set(colors::transparent());
  }
  // Hover and the background inset, reset on a full apply for the same
  // reason the fill is: a config that stopped naming them has withdrawn
  // them, and code that sets them by hand does so after this every frame.
  // A restyle still touches only what it names.
  if (entity.has<HasColor>()) {
    auto &color = entity.get<HasColor>();
    if (config.hover_color.has_value() || !overlay)
      color.hover_color = config.hover_color;
    if (config.skip_hover_override.has_value() || !overlay)
      color.skip_hover_override = config.skip_hover_override.value_or(false);
    if (config.bg_inset.has_value() || !overlay)
      color.bg_inset = config.bg_inset;
  }
  if (config.image_tint.has_value()) {
    entity.toggleComponent<HasImageTint>(true, *config.image_tint)->color =
        *config.image_tint;
  } else if (!overlay) {
    entity.toggleComponent<HasImageTint>(false);
  }
  // opacity has no "unset" value, so in overlay mode a default 1.0 is treated
  // as "not mentioned" rather than "make it opaque".
  const bool clear_opacity = config.draw_only && config.opacity == 1.0f;
  const bool set_opacity =
      !clear_opacity && (!overlay || config.opacity != 1.0f);
  if (clear_opacity || set_opacity) {
    if (auto *opacity = entity.toggleComponent<HasOpacity>(set_opacity))
      opacity->value = std::clamp(config.opacity, 0.0f, 1.0f);
  }
  // Apply cursor type if specified
  if (config.cursor_type.has_value()) {
    entity.addComponentIfMissing<HasCursor>(config.cursor_type.value());
  }
  if (entity.has<HasUIModifiers>()) {
    auto &prior = entity.get<HasUIModifiers>();
    prior.scale = 1.0f;
    prior.translate_x = 0.f;
    prior.translate_y = 0.f;
    prior.rotation = 0.f;
    prior.origin_x = 0.5f;
    prior.origin_y = 0.5f;
  }
  // Apply UI modifiers (scale, translate) if any are non-default
  bool needs_modifiers = config.scale != 1.0f || config.rotation != 0.0f ||
                         config.translate_x.value != 0.0f ||
                         config.translate_y.value != 0.0f;
  if (needs_modifiers) {
    auto &mods = entity.addComponentIfMissing<HasUIModifiers>();
    // Apply scale (visual scaling after layout - smooth for animations)
    mods.scale = config.scale;
    mods.rotation = config.rotation;
    // Resolve each axis against its own screen dimension (720p
    // baseline without a resolution singleton). Both axes used the
    // height, so a width-referenced x (w1280) was scaled by the
    // height at any non-square resolution. The height is also passed
    // as the explicit cross-reference for Height-tagged sizes.
    float screen_width = 1280.f;
    float screen_height = 720.f;
    if (auto *pcr = EntityHelper::get_singleton_cmp<
            window_manager::ProvidesCurrentResolution>()) {
      screen_width = static_cast<float>(pcr->current_resolution.width);
      screen_height = static_cast<float>(pcr->current_resolution.height);
    }
    // Use scaling-mode-aware overload so absolute positions scale with
    // ui_scale in Adaptive mode (web-like zoom).
    auto scaling = entity.get<UIComponent>().resolved_scaling_mode;
    float uis = ctx.theme.ui_scale;
    float resolved_tx = resolve_to_pixels(config.translate_x, screen_width,
                                          scaling, uis, screen_height);
    float resolved_ty = resolve_to_pixels(config.translate_y, screen_height,
                                          scaling, uis, screen_height);

    auto &uic = entity.get<UIComponent>();
    if (uic.absolute) {
      // For absolute elements, translate IS their position. Store it on
      // UIComponent so the layout system can use it directly (to position
      // children correctly). Clear translate from HasUIModifiers so it
      // doesn't get applied again at render time.
      uic.absolute_pos_x = resolved_tx;
      uic.absolute_pos_y = resolved_ty;
      uic.absolute_offset_x = config.translate_x;
      uic.absolute_offset_y = config.translate_y;
      uic.absolute_offset_is_size = true;
      mods.translate_x = 0.f;
      mods.translate_y = 0.f;
    } else {
      // For flow elements, translate is a visual-only transform
      mods.translate_x = resolved_tx;
      mods.translate_y = resolved_ty;
    }
  } else if (!overlay) {
    // Reset modifiers if component exists but no modifiers needed
    if (entity.has<HasUIModifiers>()) {
      auto &mods = entity.get<HasUIModifiers>();
      mods.scale = 1.0f;
      mods.translate_x = 0.0f;
      mods.translate_y = 0.0f;
    }
    // Always reset absolute position when no translate is set
    entity.get<UIComponent>().absolute_pos_x = 0.f;
    entity.get<UIComponent>().absolute_pos_y = 0.f;
    entity.get<UIComponent>().absolute_offset_is_size = false;
  }
}

// Overlay a config onto an element that already exists: applies every field
// apply_visuals can detect as explicitly set, leaves the rest alone. Layout
// enums and plain bools have no "unset" value, so they are not restylable.
//
// Call this from the build pass. It relies on the element's own config having
// re-applied (and reset) first this frame, which is what makes a conditional
// restyle revert on its own when the condition goes false.
inline void apply_restyle(HasUIContext auto &ctx, Entity &entity,
                          const ComponentConfig &config) {
  const bool sets_background = Theme::is_valid(config.color_usage) ||
                               config.color_usage == Theme::Usage::Custom ||
                               config.color_usage == Theme::Usage::None;

  apply_visuals(ctx, entity, config, /*overlay=*/true);

  // Gradient/line are explicit-set overlays here, like the visuals above:
  // apply_visuals does not carry them, so a restyle naming one applies it.
  // Lines replace rather than append, or a restyle run every frame would
  // grow the stroke list without bound.
  if (config.gradient.has_value())
    static_cast<GradientFill &>(entity.addComponentIfMissing<HasGradient>()) =
        *config.gradient;
  if (!config.lines.empty())
    entity.addComponentIfMissing<HasLine>().lines = config.lines;

  // apply_label seeds HasLabel::background_hint from the config background and
  // auto-contrast text reads it. A live hint means auto-contrast is on, so a
  // new background has to refresh it or light text stays on a light fill.
  // A restyled gradient wins over a restyled flat background, as in apply_label.
  if (entity.has<HasLabel>() &&
      entity.get<HasLabel>().background_hint.has_value()) {
    if (config.gradient.has_value()) {
      entity.get<HasLabel>().set_background_hint(
          gradient_background_hint(*config.gradient));
    } else if (sets_background && entity.has<HasColor>()) {
      entity.get<HasLabel>().set_background_hint(
          config.color_usage == Theme::Usage::None ? ctx.theme.background
                                                   : entity.get<HasColor>().color());
    }
  }
}

inline bool add_missing_components(HasUIContext auto &ctx, Entity &entity,
Entity &parent, const ComponentConfig &config,
                                   const std::string &debug_name = "",
                                   ComponentType component_type =
                                       ComponentType::Div) {
  (void)debug_name;
  bool created = false;

  if (entity.is_missing<UIComponent>()) {
    entity.addComponent<ui::UIComponent>(entity.id).set_parent(parent.id);
    if (!config.draw_only)
      entity.addComponent<UIComponentDebug>(debug_name);

    created = true;
  }
  if (config.draw_only)
    entity.removeComponentIfExists<UIComponentDebug>();

  if (!entity.has<UIComponentDebug>()) {
  } else if (!config.debug_name.empty()) {
    entity.get<UIComponentDebug>().set(config.debug_name);
  } else if (!config.label.empty()) {
    // Auto-derive debug name from label: "<label> <component_type>"
    entity.get<UIComponentDebug>().set_from_label(
        debug_name.empty() ? config.label
                           : fmt::format("{} {}", config.label, debug_name));
  }

  UIComponent &parent_cmp = parent.get<UIComponent>();
  parent_cmp.add_child(entity.id);

  apply_flags(entity, config);
  apply_layout(entity, config);
  resolve_scaling_mode(entity, ctx, config);
  apply_visuals(ctx, entity, config);
  run_init_hooks(ctx, entity, config);
  if (auto *hs = entity.toggleComponent<HasShader>(config.shader != nullptr))
    hs->shader = config.shader;
  if (auto *hb =
          entity.toggleComponent<HasBlend>(config.blend_mode.has_value()))
    hb->mode = *config.blend_mode;
  if (config.blur > 0.f)
    entity.addComponentIfMissing<HasBlur>().radius = config.blur;
  if (config.origin_x != 0.5f || config.origin_y != 0.5f) {
    auto &mods = entity.addComponentIfMissing<HasUIModifiers>();
    mods.origin_x = config.origin_x;
    mods.origin_y = config.origin_y;
  }
  entity.addComponentIfMissing<HasThemeSnapshot>().theme = ctx.theme;
  apply_label(ctx, entity, config);
  apply_accessibility(entity, config,
                      default_accessible_role(component_type));
  apply_texture(entity, config);
  apply_shadow(entity, config);
  apply_glow(entity, config);
  apply_border(entity, config);
  apply_bevel(entity, config);
  apply_nine_slice(entity, config);
  apply_on_draw(entity, config);
  apply_gradient_line(entity, config);
  apply_render_layer(ctx, entity, parent, config);
  return created;
}

// Validate ComponentConfig for common issues.
// Only runs when validation mode is Warn or Strict.
inline void validate_config(const ComponentConfig &config,
                            const std::string &debug_name) {
  const auto &validation = UIStylingDefaults::get().get_validation_config();
  if (validation.mode == ValidationMode::Silent)
    return;

  // This runs for every element every frame, so an un-deduped warn buries the
  // log in thousands of identical lines. Once per distinct message is enough:
  // these are static config mistakes, not events.
  static std::unordered_set<std::string> warned;
  auto emit = [&](const std::string &full) {
    if (!warned.insert(full).second)
      return;
    if (validation.mode == ValidationMode::Strict) {
      log_error("{}", full);
    } else {
      log_warn("{}", full);
    }
  };

  auto warn = [&](const std::string &msg) {
    std::string name = !config.debug_name.empty()
                           ? config.debug_name
                           : (!debug_name.empty() ? debug_name : "<unnamed>");
    emit("[UI Config] " + name + ": " + msg);
  };

  // Warn: fill_parent on both axes without explicit parent size hint
  // (This is the most common gotcha for new users)
  if (config.size.x_axis.dim == Dim::Percent &&
      config.size.x_axis.value >= 1.0f &&
      config.size.y_axis.dim == Dim::Percent &&
      config.size.y_axis.value >= 1.0f && config.is_absolute) {
    warn("fill_parent() with absolute positioning may not reference "
         "the expected parent. Consider using explicit pixel sizes.");
  }

  // Warn: text without any font specified and no global default.
  // Deliberately not named after the element that tripped it -- the condition
  // is global, so every text element reports it and the fix is the same one
  // call. Naming them would print the same advice once per widget.
  if (!config.label.empty() && !config.has_font_override()) {
    auto &defaults = UIStylingDefaults::get();
    if (defaults.default_font_name == UIComponent::UNSET_FONT) {
      emit("[UI Config] No global default font is set, so text elements have "
           "no font. Call UIStylingDefaults::get().set_default_font(), or "
           ".with_font() per element.");
    }
  }
}

inline ComponentConfig meta_child_config(const ComponentConfig &source) {
  ComponentConfig child;
  child.with_background(Theme::Usage::None)
      .with_internal(true)
      .with_ignore_pointer_events()
      .with_skip_grid_snap(source.skip_grid_snap)
      .with_text_inset(0.f, 0.f);
  child.font_name = source.font_name;
  child.font_weight = source.font_weight;
  child.font_size = source.font_size;
  child.font_size_explicitly_set = source.font_size_explicitly_set;
  child.font_size_is_default = source.font_size_is_default;
  child.disabled = source.disabled;
  child.hidden = source.hidden;
  child.skip_when_tabbing = true;
  child.takes_focus = false;
  child.pseudo_locale_exempt = source.pseudo_locale_exempt;
  child.letter_spacing = source.letter_spacing;
  child.scaling_mode = source.scaling_mode;
  child.render_layer = source.render_layer;
  child.render_layer_offset = source.render_layer_offset;
  child.text_stroke_config = source.text_stroke_config;
  child.text_shadow_config = source.text_shadow_config;
  child.text_effects_config = source.text_effects_config;
  return child;
}
} // namespace detail

inline bool init_component(HasUIContext auto &ctx, EntityParent ep_pair,
                           ComponentConfig &config,
                           ComponentType component_type,
                           bool enable_color = false,
                           const std::string &debug_name = "") {
  auto [entity, parent] = deref(ep_pair);
  detail::overwrite_defaults(ctx, config, component_type, enable_color);
  detail::validate_config(config, debug_name);

  std::optional<ComponentConfig> source;
  if (config.label_meta && !config.label_meta->text.empty() &&
      !config.label.empty() &&
      (component_type == ComponentType::Div ||
       component_type == ComponentType::Button)) {
    source = config;
    if (config.accessible.name.empty())
      config.accessible.name = config.label;
    if (config.accessible.value.empty())
      config.accessible.value = config.label_meta->text;
    config.label.clear();
    config.styled_label.clear();
    config.rich_label = false;
    config.label_meta.reset();
    config.text_selectable = false;
    config.unit_motion.reset();
    config.flex_direction = FlexDirection::Row;
    config.flex_wrap = FlexWrap::NoWrap;
    config.align_items = AlignItems::Center;
    config.justify_content = JustifyContent::FlexStart;
    config.flex_gap = pixels(std::max(0.f, source->label_meta->gap));
  }

  const bool created = detail::add_missing_components(
      ctx, entity, parent, config, debug_name, component_type);
  if (!source)
    return created;

  if (source->debug_name.empty() && entity.has<UIComponentDebug>())
    entity.get<UIComponentDebug>().set_from_label(
        debug_name.empty() ? source->label
                           : fmt::format("{} {}", source->label, debug_name));

  const auto fits = [](const Size &s) {
    return s.dim == Dim::Children || s.dim == Dim::Text;
  };
  const bool fit_width = fits(source->size.x_axis);
  const bool fit_height = fits(source->size.y_axis);
  const Size child_height = fit_height ? children() : percent(1.f);
  const bool mirrored = detail::rtl_mirroring(*source);
  const std::string base = source->debug_name.empty() ? "label" : source->debug_name;

  ComponentConfig label_cfg = detail::meta_child_config(*source);
  label_cfg.with_size(ComponentSize{fit_width ? children() : expand(1.f),
                                    child_height})
      .with_label(source->label)
      .with_alignment(mirrored ? TextAlignment::Right : TextAlignment::Left)
      .with_text_overflow(source->text_overflow == TextOverflow::Wrap
                              ? TextOverflow::Ellipsis
                              : source->text_overflow)
      .with_debug_name(fmt::format("{}_label", base));
  label_cfg.styled_label = source->styled_label;
  label_cfg.rich_label = source->rich_label;
  label_cfg.text_selectable = source->text_selectable;
  label_cfg.unit_motion = source->unit_motion;
  label_cfg.text_color_usage = source->text_color_usage;
  label_cfg.custom_text_color = source->custom_text_color;
  label_cfg.auto_text_color = source->auto_text_color;
  label_cfg.text_x_offset = source->text_x_offset;
  label_cfg.text_y_offset = source->text_y_offset;

  ComponentConfig meta_cfg = detail::meta_child_config(*source);
  meta_cfg.with_size(ComponentSize{children(), child_height})
      .with_label(source->label_meta->text)
      .with_alignment(mirrored ? TextAlignment::Left : TextAlignment::Right)
      .with_text_overflow(TextOverflow::Clip)
      .with_debug_name(fmt::format("{}_meta", base));
  if (source->label_meta->color)
    meta_cfg.with_custom_text_color(*source->label_meta->color);
  else
    meta_cfg.with_text_color(Theme::Usage::FontMuted);

  auto label_pair = mk(entity, 0);
  init_component(ctx, label_pair, label_cfg, ComponentType::Div, false,
                 "meta_label");
  auto meta_pair = mk(entity, 1);
  init_component(ctx, meta_pair, meta_cfg, ComponentType::Div, false,
                 "meta");

  if (source->auto_text_color) {
    const Color behind =
        source->gradient
            ? gradient_background_hint(*source->gradient)
            : entity.has<HasColor>() && entity.get<HasColor>().color().a > 0
                  ? entity.get<HasColor>().color()
                  : ctx.theme.background;
    for (Entity *child : {&label_pair.first.get(), &meta_pair.first.get()})
      if (child->has<HasLabel>() &&
          !child->get<HasLabel>().explicit_text_color.has_value())
        child->get<HasLabel>().set_background_hint(behind);
  }
  return created;
}

template <typename Component, typename... CArgs>
Component &init_state(Entity &entity,
                      const std::function<void(Component &)> &cb,
                      CArgs &&...args) {
  auto &cmp =
      entity.addComponentIfMissing<Component>(std::forward<CArgs>(args)...);
  cb(cmp);
  return cmp;
}

} // namespace imm

} // namespace ui

} // namespace afterhours
