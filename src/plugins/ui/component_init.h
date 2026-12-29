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

inline bool padding_is_unset(const ComponentConfig &config) {
  return !config.padding_explicitly_set &&
         config.padding.top.dim == Dim::None &&
         config.padding.left.dim == Dim::None &&
         config.padding.bottom.dim == Dim::None &&
         config.padding.right.dim == Dim::None;
}

// Spacing::sm for a button that is built out of children -- an icon beside a
// label, a menu row with its mark and shortcut hung off it, a swatch chip.
// Those offsets are written against a padded content box, so the composite
// says so here instead of every button in the library carrying padding
// nobody asked for. The caller's padding and a registered Button default
// both win, and padding_is_default keeps the label-padding warning off a
// row whose children happen to be absent this frame.
inline void pad_button_if_unset(ComponentConfig &config) {
  if (!padding_is_unset(config))
    return;
  if (!config.is_internal) {
    if (const auto *def = UIStylingDefaults::get().find_component_config(
            ComponentType::Button);
        def && !padding_is_unset(*def))
      return;
  }
  config.with_padding(Spacing::sm);
  config.padding_is_default = true;
}
// The nearest ancestor that was given a face for its subtree. Read before
// defaults merge, while "the caller named no font" is still sayable --
// afterwards the app default sits in the same field and an explicit default
// would be overridden along with it.
inline void apply_inherited_font(Entity &parent, ComponentConfig &config) {
  if (config.font_name != UIComponent::UNSET_FONT)
    return;
  Entity *current = &parent;
  for (int depth = 0; current && depth < 64; ++depth) {
    if (current->has<HasInheritedFont>()) {
      const std::string &name = current->get<HasInheritedFont>().font_name;
      if (!name.empty() && name != UIComponent::UNSET_FONT) {
        config.font_name = name;
        return;
      }
    }
    if (!current->has<UIComponent>())
      return;
    const EntityID parent_id = current->get<UIComponent>().parent;
    if (parent_id < 0)
      return;
    auto next = UICollectionHolder::getEntityForID(parent_id);
    current = next.has_value() ? &next.asE() : nullptr;
  }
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
    // No default padding. Spacing::sm used to land here unasked, and in
    // Proportional mode that is a fraction of the screen height, so a
    // children()-sized button changed size when the window did and a
    // dropdown stated at 200 came out 228 wide at 640 tall. A label-only
    // button never saw it -- padding does not move a label -- which is why
    // it survived: only auto-sized and child-carrying buttons paid. Ask
    // with with_padding(Spacing::sm), or register a Button default; the
    // composites built out of children already do (pad_button_if_unset).
  }

  if (enable_color && config.color_usage == Theme::Usage::Default)
    config.with_color_usage(Theme::Usage::Primary);

  // A control centres its own label; a Div is a text container and reads left.
  // Centring both made every unaligned list row and table cell centre itself,
  // so a column of eight had eight left edges. In the RtlWords pseudo-locale
  // only the Div default flips, to the right where an RTL run starts: a
  // centred control label is centred in any direction, and flipping it
  // pushed it against the right edge until it clipped.
  if (config.label_alignment == TextAlignment::None) {
    if (component_type == ComponentType::Div)
      config.with_alignment(rtl_mirroring(config) ? TextAlignment::Right
                                                  : TextAlignment::Left);
    else
      config.with_alignment(TextAlignment::Center);
  }

  if (!config.rounded_corners.has_value()) {
    config.with_rounded_corners(ctx.theme.rounded_corners);
  }
  // Precedence: caller px > caller roundness > theme px > theme roundness.
  // The theme's pixel radius must not reach a caller who asked for a fraction,
  // because radius_px wins in resolve_roundness -- filling both in
  // unconditionally would let a theme default silently beat with_roundness().
  const bool caller_chose_a_fraction =
      config.roundness.has_value() || config.corner_radii.has_value();
  if (!config.roundness.has_value()) {
    config.roundness = ctx.theme.roundness;
  }
  if (!config.corner_radius.has_value() && !caller_chose_a_fraction) {
    config.corner_radius = ctx.theme.corner_radius;
  }
  if (!config.segments.has_value()) {
    config.segments = ctx.theme.segments;
  }
  if (!config.corner_curve.has_value()) {
    config.corner_curve = ctx.theme.corner_curve;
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
  case ComponentType::Breadcrumbs: return AccessibleRole::Group;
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
  entity.get<UIComponent>().focus_ring_dotted = config.focus_ring_dotted;
  entity.get<UIComponent>().focus_ring_style = config.focus_ring_style;
  if (config.consumes_directional_input)
    entity.addComponentIfMissing<ConsumesDirectionalInput>();
  entity.toggleComponent<FocusScope>(config.focus_scope);
  // Toggled, not only added: an entity reused for a widget whose preset no
  // longer expands it must not keep last frame's bigger target.
  if (auto *expand = entity.toggleComponent<HasHitExpand>(
          config.hit_expand.has_value())) {
    expand->pad_x = config.hit_expand->x;
    expand->pad_y = config.hit_expand->y;
  }
  // toggleComponent keeps a live HasFocusGroup, which is where the
  // remembered member survives the rebuild.
  entity.toggleComponent<HasFocusGroup>(config.focus_group);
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
  // The config owns only the listener it put there. A slider track or a
  // text area adds its own after init, and a later config that does not
  // mention dragging must not take that away; one that does mention it
  // sets the threshold on the widget's listener without stealing the
  // callback that makes the widget work.
  if (config.drag_listener) {
    const bool fresh = entity.is_missing<HasDragListener>();
    auto &drag = entity.addComponentIfMissing<HasDragListener>(
        [](Entity &) {});
    if (fresh || drag.config_owned) {
      drag.config_owned = true;
      drag.cb = config.on_drag ? config.on_drag
                               : std::function<void(Entity &)>(
                                     [](Entity &) {});
    }
    drag.threshold_px = config.drag_threshold_px;
  } else if (entity.has<HasDragListener>() &&
             entity.get<HasDragListener>().config_owned) {
    entity.removeComponentIfExists<HasDragListener>();
  }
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
  cmp.order = config.order;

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
          config.tooltip_padding, config.tooltip_gap,
          config.tooltip_style.value_or(TooltipStyle{}))) {
    tip->text = pseudo_localize(config.tooltip_text, pseudo);
    tip->delay = config.tooltip_delay;
    tip->placement = config.tooltip_placement;
    tip->font_size = config.tooltip_font_size;
    tip->padding = config.tooltip_padding;
    tip->gap = config.tooltip_gap;
    tip->style = config.tooltip_style.value_or(TooltipStyle{});
  }

  if (config.label.empty() && !entity.has<ui::HasLabel>())
    return;
  auto &lbl = entity.addComponentIfMissing<ui::HasLabel>(
      pseudo_localize(config.label, pseudo), config.disabled);
  lbl.set_label(pseudo_localize(config.label, pseudo))
      .set_disabled(config.disabled)
      .set_alignment(config.label_alignment)
      .set_text_overflow(config.text_overflow)
      .set_letter_spacing(config.letter_spacing.value_or(0.f))
      .set_advance(config.text_advance())
      .set_text_inset(config.text_inset)
      .set_line_height(config.text_area_line_height)
      .set_spans(pseudo_localize_spans(config.styled_label, pseudo));
  lbl.text_x_offset = config.text_x_offset;
  lbl.text_y_offset = config.text_y_offset;

  // Set explicit text color if specified via with_text_color()
  if (config.text_color_usage == Theme::Usage::Custom &&
      config.custom_text_color.has_value()) {
    lbl.set_explicit_text_color(config.custom_text_color.value());
  } else if (Theme::is_valid(config.text_color_usage)) {
    // Undimmed: resolve_label_color applies the disabled look once, and this
    // used to hand it a colour that had already been through
    // disabled_variant, so a usage-coloured label was dimmed twice and a
    // custom-coloured one once.
    lbl.set_explicit_text_color(ctx.theme.from_usage(config.text_color_usage));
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

  lbl.disabled_text_color = config.disabled_text_color;
  // Styled runs carry their own colours and used to keep them at full
  // strength on a disabled widget, which is a label that looks live.
  if (config.disabled)
    for (auto &span : lbl.spans) {
      span.color = config.disabled_text_color.value_or(
          ctx.theme.disabled_text_variant(span.color));
      if (span.decoration_color)
        span.decoration_color =
            ctx.theme.disabled_text_variant(*span.decoration_color);
      if (span.background_color)
        span.background_color =
            ctx.theme.disabled_variant(*span.background_color);
    }

  // Set background_hint for auto-contrast text color (Garnish integration)
  // Note: Check config directly since HasColor is added later in apply_config()
  if (config.auto_text_color) {
    if (config.disabled && config.disabled_background.has_value()) {
      lbl.set_background_hint(config.disabled_background.value());
    } else if (config.gradient.has_value()) {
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

inline void apply_state_edges(Entity &entity, const ComponentConfig &config) {
  if (auto *edges = entity.toggleComponent<HasStateEdges>(
          config.state_edges && config.state_edges->any()))
    edges->edges = *config.state_edges;
}

inline void apply_bevel(Entity &entity, const ComponentConfig &config) {
  entity.toggleComponent<HasBevelBorder>(
      config.has_bevel(),
      config.has_bevel() ? config.bevel_config.value() : BevelBorder{});
}

inline void apply_gradient_line(Entity &entity, const ComponentConfig &config) {
  // A stated disabled background is the fill, so the gradient stands down
  // for it the way it stands down for nothing else.
  if (auto *g = entity.toggleComponent<HasGradient>(
          config.gradient.has_value() &&
          !(config.disabled && config.disabled_background.has_value())))
    static_cast<GradientFill &>(*g) = *config.gradient;
  if (auto *l = entity.toggleComponent<HasLine>(!config.lines.empty()))
    l->lines = config.lines;
  if (auto *p = entity.toggleComponent<HasPath>(!config.paths.empty()))
    p->paths = config.paths;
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
  const int layer = config.render_layer_offset != 0
                        ? parent_layer + config.render_layer_offset
                        : std::max(config.render_layer, parent_layer);
  entity.get<UIComponent>().render_layer = layer;
  ctx.queue_render(RenderInfo{entity.id, layer});
}

inline void apply_nine_slice(Entity &entity, const ComponentConfig &config) {
  if (auto *hn =
          entity.toggleComponent<HasNineSliceBorder>(config.has_nine_slice()))
    hn->nine_slice = config.nine_slice_config.value();
}

// What apply_visuals would put in HasColor, without an entity to put it on.
// Nullopt in overlay mode when the config names no colour at all.
inline std::optional<Color>
resolved_background_color(HasUIContext auto &ctx, const ComponentConfig &config,
                          bool overlay = false) {
  // Exactly as stated: the caller filed this opacity already.
  if (config.disabled && config.disabled_background.has_value())
    return config.disabled_background.value();
  if (Theme::is_valid(config.color_usage))
    return ctx.theme.from_usage(config.color_usage, config.disabled);
  if (config.color_usage == Theme::Usage::Custom) {
    if (!config.custom_color.has_value())
      return colors::UI_PINK;
    // Dim like the theme branch above; without it disabled looked enabled.
    return config.disabled
               ? ctx.theme.disabled_variant(config.custom_color.value())
               : config.custom_color.value();
  }
  if (config.color_usage == Theme::Usage::None ||
      (!overlay && config.color_usage == Theme::Usage::Default))
    // Auto-add transparent background for elements that don't specify
    // a color, so child divs don't retain stale backgrounds.
    return colors::transparent();
  return std::nullopt;
}

// A compound widget's painted box, styled from the config its child entity
// used to be built with. Going through overwrite_defaults is the point:
// the theme's corners, radius and segments land exactly where they landed
// before, so nobody has to keep a second copy of those defaults in sync.
inline WidgetPartStyle widget_part_style(HasUIContext auto &ctx,
                                         ComponentConfig config) {
  overwrite_defaults(ctx, config, ComponentType::Div, false);
  WidgetPartStyle style;
  style.color = resolved_background_color(ctx, config)
                    .value_or(colors::transparent());
  if (config.rounded_corners.has_value() && config.rounded_corners->any()) {
    style.corners = config.rounded_corners.value();
    style.roundness = config.roundness.value_or(0.5f);
    style.radius_px = config.corner_radius;
    style.corner_radii = config.corner_radii;
    style.corner_curve = config.corner_curve.value_or(CornerCurve::Circular);
    style.segments = config.segments.value_or(8);
  }
  if (config.has_border())
    style.border = config.border_config.value();
  return style;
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
          .set_corner_radii(config.corner_radii)
          .set_corner_curve(config.corner_curve.value_or(CornerCurve::Circular))
          .set_segments(config.segments.value_or(8));
    } else {
      entity.toggleComponent<HasRoundedCorners>(false);
    }
  } else if (entity.has<HasRoundedCorners>() &&
             (config.corner_radii.has_value() ||
              config.corner_curve.has_value())) {
    // A restyle naming only the shape.
    auto &corners = entity.get<HasRoundedCorners>();
    if (config.corner_radii.has_value())
      corners.corner_radii = config.corner_radii;
    if (config.corner_curve.has_value())
      corners.corner_curve = config.corner_curve.value();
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
      entity.get<HasClipChildren>().rotated = config.rotated_clip;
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
      if (config.scrollbar_style.has_value())
        config.scrollbar_style->apply_to(sv);
      if (config.scroll_marks.has_value())
        sv.scroll_marks = *config.scroll_marks;
      // Timing last: ScrollbarStyle::show is the coarse on/off, an explicit
      // visibility is the specific answer and wins over it.
      if (config.scrollbar_visibility.has_value())
        sv.set_scrollbar_visibility(*config.scrollbar_visibility);
      config.scroll_options.apply_to(sv);
    } else if (entity.has<HasScrollView>() &&
               entity.get<HasScrollView>().config_owned) {
      entity.removeComponentIfExists<HasScrollView>();
    }
  }

  if (config.draggable_children) {
    entity.enableTag(DragTag::Group);
    auto &group = entity.addComponentIfMissing<HasDragGroup>();
    group.id = config.drag_group_id;
    group.accept_from = config.drag_accept_from;
    group.motion = config.drag_motion;
  } else if (!overlay) {
    // A reused entity that stopped being a drag group used to keep the tag,
    // so its children stayed draggable after the caller turned it off.
    entity.disableTag(DragTag::Group);
    entity.removeComponentIfExists<HasDragGroup>();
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

  if (const auto background = resolved_background_color(ctx, config, overlay)) {
    entity.addComponentIfMissing<HasColor>(*background);
    entity.get<HasColor>().set(*background);
  }
  // Hover and the background inset, reset on a full apply for the same
  // reason the fill is: a config that stopped naming them has withdrawn
  // them, and code that sets them by hand does so after this every frame.
  // A restyle still touches only what it names.
  if (entity.has<HasColor>()) {
    auto &color = entity.get<HasColor>();
    if (config.hover_color.has_value() || !overlay)
      color.hover_color = config.hover_color;
    if (config.pressed_color.has_value() || !overlay)
      color.pressed_color = config.pressed_color;
    if (config.skip_hover_override.has_value() || !overlay)
      color.skip_hover_override = config.skip_hover_override.value_or(false);
    if (config.bg_inset.has_value() || !overlay) {
      // Mirrored on a copy, like padding and margin: in the RTL
      // pseudo-locale the roomy trailing edge is the left one, and the
      // caller's config has to survive being reused next frame.
      color.bg_inset = config.bg_inset;
      if (color.bg_inset && rtl_mirroring(config))
        std::swap(color.bg_inset->left, color.bg_inset->right);
    }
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
    prior.scale_x = 1.0f;
    prior.scale_y = 1.0f;
    prior.skew_x = prior.skew_y = 0.f;
    prior.rotate_x = prior.rotate_y = prior.perspective = 0.f;
    prior.clip_inset.reset();
    prior.layout_transform.reset();
    prior.translate_x = 0.f;
    prior.translate_y = 0.f;
    prior.rotation = 0.f;
    prior.origin_x = 0.5f;
    prior.origin_y = 0.5f;
  }
  // Apply UI modifiers (scale, translate) if any are non-default
  bool needs_modifiers = config.scale != 1.0f || config.scale_x != 1.0f ||
                         config.scale_y != 1.0f || config.skew_x != 0.0f ||
                         config.skew_y != 0.0f || config.rotate_x != 0.0f ||
                         config.rotate_y != 0.0f ||
                         config.clip_inset.has_value() ||
                         config.rotation != 0.0f ||
                         config.translate_x.value != 0.0f ||
                         config.translate_y.value != 0.0f;
  if (needs_modifiers) {
    auto &mods = entity.addComponentIfMissing<HasUIModifiers>();
    // Apply scale (visual scaling after layout - smooth for animations)
    mods.scale = config.scale;
    mods.scale_x = config.scale_x;
    mods.scale_y = config.scale_y;
    mods.skew_x = config.skew_x;
    mods.skew_y = config.skew_y;
    mods.rotate_x = config.rotate_x;
    mods.rotate_y = config.rotate_y;
    mods.perspective = config.perspective;
    mods.clip_inset = config.clip_inset;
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
    auto &uic = entity.get<UIComponent>();
    auto scaling = uic.resolved_scaling_mode;
    float uis = ctx.theme.ui_scale;
    // A percent absolute offset means a fraction of the parent's content
    // box, which only the solver knows, so it's stored as a Size below and
    // resolved there. Running it through resolve_to_pixels first warned
    // about a dim it can't handle and kept the raw fraction as a position.
    const auto resolved = [&](const Size &size, float screen) {
      return uic.absolute && size.dim == Dim::Percent
                 ? 0.f
                 : resolve_to_pixels(size, screen, scaling, uis,
                                     screen_height, screen_width);
    };
    float resolved_tx = resolved(config.translate_x, screen_width);
    float resolved_ty = resolved(config.translate_y, screen_height);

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
      mods.scale_x = 1.0f;
      mods.scale_y = 1.0f;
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
  if (!config.paths.empty())
    entity.addComponentIfMissing<HasPath>().paths = config.paths;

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

  // The build is the tree. A reused entity kept the parent it was created
  // under, so a card mk_item() moved to another list laid out there and then
  // painted through the old list's transform, on top of whatever was below.
  entity.get<UIComponent>().set_parent(parent.id);
  UIComponent &parent_cmp = parent.get<UIComponent>();
  parent_cmp.add_child(entity.id);

  apply_flags(entity, config);
  apply_layout(entity, config);
  entity.get<UIComponent>().absolute_children_use_box =
      component_type == ComponentType::Button;
  resolve_scaling_mode(entity, ctx, config);
  apply_visuals(ctx, entity, config);
  run_init_hooks(ctx, entity, config);
  if (auto *hs = entity.toggleComponent<HasShader>(config.shader != nullptr)) {
    hs->shader = config.shader;
    hs->effect = config.element_shader;
  }
  if (auto *hb =
          entity.toggleComponent<HasBlend>(config.blend_mode.has_value()))
    hb->mode = *config.blend_mode;
  if (config.blur > 0.f)
    entity.addComponentIfMissing<HasBlur>().radius = config.blur;
  if (auto *glass =
          entity.toggleComponent<HasBackdropBlur>(config.backdrop_blur.has_value()))
    glass->material = *config.backdrop_blur;
  if (auto *hp =
          entity.toggleComponent<HasPerspective>(config.perspective_record.has_value())) {
    hp->transform = {config.rotate_x, config.rotate_y, config.perspective,
                     config.origin_x, config.origin_y};
  }
  if (auto *hc =
          entity.toggleComponent<HasClipPath>(config.clip_path.has_value()))
    hc->path = *config.clip_path;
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
  apply_state_edges(entity, config);
  apply_nine_slice(entity, config);
  apply_on_draw(entity, config);
  apply_gradient_line(entity, config);
  if (auto *anchor = entity.toggleComponent<HasWorldAnchor>(
          config.world_anchor.has_value()))
    static_cast<WorldAnchor &>(*anchor) = *config.world_anchor;
  apply_render_layer(ctx, entity, parent, config);
  run_post_init_hooks(ctx, entity, config);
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

} // namespace detail

namespace detail {
// The label and the meta as real children, which is what lets autolayout
// own the hard part: the label expands into what the content-sized meta
// leaves, both renderers draw ordinary labels, and RTL mirroring reverses
// the row the way it reverses every other one.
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
  child.letter_spacing_em = source.letter_spacing_em;
  child.tabular_numbers = source.tabular_numbers;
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
  detail::apply_inherited_font(parent, config);
  detail::overwrite_defaults(ctx, config, component_type, enable_color);
  detail::validate_config(config, debug_name);

  std::optional<ComponentConfig> source;
  // Rows and buttons only: a slider or a text field owns its own children,
  // and a slot injected under one would fight the widget for the same space.
  if (config.label_meta && !config.label_meta->text.empty() &&
      !config.label.empty() &&
      (component_type == ComponentType::Div ||
       component_type == ComponentType::Button)) {
    source = config;
    // The parent keeps the name and gains the meta as its value, so a
    // screen reader hears "Save game, Ctrl+S" rather than two loose texts.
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

  const bool fit_width = source->size.x_axis.dim == Dim::Children ||
                         source->size.x_axis.dim == Dim::Text;
  const bool fit_height = source->size.y_axis.dim == Dim::Children ||
                          source->size.y_axis.dim == Dim::Text;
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

  // Children are transparent, so auto-contrast has to be told about the
  // fill they actually sit on or a default button gets dark text.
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
