#pragma once

// A two-kilobyte config being built, copied, merged and inherited. The
// special members are defaulted here rather than written out, so the field
// list stays the struct's own and a new field cannot be forgotten by a hand
// written copy; apply_overrides_from is the hand-maintained list, and it
// already carries the note about that. The deprecated style presets are at
// the bottom, because a preset nobody calls should not be parsed by every
// screen either.

#include "component_config.h"

#include <algorithm>
#include <cmath>

namespace afterhours::ui::imm {

AH_DEF ComponentConfig::ComponentConfig() = default;

AH_DEF ComponentConfig::ComponentConfig(const ComponentConfig &other) =
    default;

AH_DEF ComponentConfig::ComponentConfig(ComponentConfig &&other) noexcept =
    default;

AH_DEF ComponentConfig &
ComponentConfig::operator=(const ComponentConfig &other) = default;

AH_DEF ComponentConfig &
ComponentConfig::operator=(ComponentConfig &&other) noexcept = default;

AH_DEF ComponentConfig::~ComponentConfig() = default;

AH_DEF ComponentConfig::ComponentConfig(const char *lbl) : label(lbl) {}

AH_DEF ComponentConfig::ComponentConfig(std::string_view lbl) : label(lbl) {}

AH_DEF void ComponentConfig::warn_if_off_the_type_scale(Size s) const {
  if (!imm::UIStylingDefaults::get().get_validation_config()
           .enforce_font_size_tiers)
    return;
  const auto &sizing = imm::ThemeDefaults::get().theme.font_sizing;
  for (const auto tier : {FontSizing::Tier::Small, FontSizing::Tier::Medium,
                          FontSizing::Tier::Large, FontSizing::Tier::XL}) {
    if (std::fabs(h720(sizing.get(tier)).value - s.value) < 0.001f)
      return;
  }
  warn_once(static_cast<int>(s.value * 100.f),
            "font size {} is not one of the Small/Medium/Large/XL tiers. "
            "Use with_font_size(FontSize::...) so the scale stays a scale.",
            s.value);
}

AH_DEF Color ComponentConfig::resolve_background_color(
    const Theme &theme) const {
  if (color_usage == Theme::Usage::Custom && custom_color.has_value()) {
    // Matches the live path in component_init.h; this one only feeds variants.
    return disabled ? theme.disabled_variant(custom_color.value())
                    : custom_color.value();
  }
  Theme::Usage usage =
      Theme::is_valid(color_usage) ? color_usage : Theme::Usage::Primary;
  return theme.from_usage(usage, disabled);
}

AH_DEF ComponentConfig &ComponentConfig::apply_automatic_defaults() {
  if (!has_padding() && !padding_explicitly_set) {
    padding = Padding{.top = DefaultSpacing::medium(),
                      .left = DefaultSpacing::medium(),
                      .bottom = DefaultSpacing::medium(),
                      .right = DefaultSpacing::medium()};
  }
  if (!has_margin()) {
    margin = Margin{.top = DefaultSpacing::small(),
                    .left = DefaultSpacing::small(),
                    .bottom = DefaultSpacing::small(),
                    .right = DefaultSpacing::small()};
  }
  if (!has_font_override()) {
    font_size = TypographyScale::base();
  }
  return *this;
}

AH_DEF ComponentConfig &ComponentConfig::apply_overrides_from(
    const ComponentConfig &overrides) {
  ComponentConfig &merged = *this;

  if (overrides.has_padding() || overrides.padding_explicitly_set) {
    merged.padding = overrides.padding;
    merged.padding_is_default = overrides.padding_is_default;
    merged.padding_explicitly_set = overrides.padding_explicitly_set;
  }
  if (overrides.has_margin())
    merged.margin = overrides.margin;
  if (overrides.has_size_override())
    merged.size = overrides.size;

  if (overrides.color_usage != Theme::Usage::Default) {
    merged.color_usage = overrides.color_usage;
    merged.custom_color = overrides.custom_color;
  }

  // Text color overrides
  if (overrides.text_color_usage != Theme::Usage::Default) {
    merged.text_color_usage = overrides.text_color_usage;
    merged.custom_text_color = overrides.custom_text_color;
  }

  if (overrides.has_label_alignment_override())
    merged.label_alignment = overrides.label_alignment;

  if (!overrides.label.empty())
    if (merged.label != overrides.label) merged.label = overrides.label;

  if (overrides.has_any_rounded_corners())
    merged.rounded_corners = overrides.rounded_corners;
  if (overrides.corner_radius.has_value())
    merged.corner_radius = overrides.corner_radius;

  if (overrides.is_disabled())
    merged.disabled = overrides.disabled;
  if (overrides.is_hidden())
    merged.hidden = overrides.hidden;
  if (overrides.skips_when_tabbing())
    merged.skip_when_tabbing = overrides.skip_when_tabbing;
  if (overrides.is_focus_scope())
    merged.focus_scope = true;
  if (overrides.focus_ring_offset.has_value())
    merged.focus_ring_offset = overrides.focus_ring_offset;
  if (overrides.focus_ring_thickness.has_value())
    merged.focus_ring_thickness = overrides.focus_ring_thickness;
  // Only when asked for: an unconditional copy would clear a base config's
  // opt-out every time it is overridden.
  if (overrides.ignore_pointer_events)
    merged.ignore_pointer_events = true;
  if (overrides.inert)
    merged.inert = true;
  if (overrides.draw_only)
    merged.draw_only = true;
  if (!overrides.takes_focus)
    merged.takes_focus = false;
  if (overrides.hoverable)
    merged.hoverable = true;
  if (overrides.pseudo_locale_exempt)
    merged.pseudo_locale_exempt = true;
  if (overrides.selects_on_focus())
    merged.select_on_focus = overrides.select_on_focus;
  if (!overrides.shortcuts.empty())
    merged.shortcuts = overrides.shortcuts;
  if (overrides.has_click_activation_override())
    merged.click_activation = overrides.click_activation;

  if (overrides.has_font_override()) {
    if (merged.font_name != overrides.font_name) merged.font_name = overrides.font_name;
  }
  if (overrides.font_weight != colors::FontWeight::Regular) {
    merged.font_weight = overrides.font_weight;
  }
  if (overrides.has_font_override() || overrides.has_font_size_override()) {
    merged.font_size = overrides.font_size;
    merged.font_size_explicitly_set = overrides.font_size_explicitly_set;
    merged.font_size_is_default = overrides.font_size_is_default;
  }

  if (overrides.has_texture())
    merged.texture_config = overrides.texture_config;
  if (overrides.image_tint.has_value())
    merged.image_tint = overrides.image_tint;
  if (overrides.has_image_alignment())
    merged.image_alignment = overrides.image_alignment;
  if (overrides.image_filter.has_value())
    merged.image_filter = overrides.image_filter;

  if (overrides.is_absolute)
    merged.is_absolute = overrides.is_absolute;
  if (overrides.absolute_anchor != AbsoluteAnchor::LeadingTop)
    merged.absolute_anchor = overrides.absolute_anchor;
  if (overrides.flex_direction != FlexDirection::Column)
    merged.flex_direction = overrides.flex_direction;
  if (overrides.render_layer != 0)
    merged.render_layer = overrides.render_layer;
  if (overrides.render_layer_offset != 0)
    merged.render_layer_offset = overrides.render_layer_offset;
  if (!overrides.tooltip_text.empty()) {
    if (merged.tooltip_text != overrides.tooltip_text) merged.tooltip_text = overrides.tooltip_text;
    merged.tooltip_delay = overrides.tooltip_delay;
    merged.tooltip_placement = overrides.tooltip_placement;
    merged.tooltip_font_size = overrides.tooltip_font_size;
    merged.tooltip_padding = overrides.tooltip_padding;
    merged.tooltip_gap = overrides.tooltip_gap;
  }
  if (!overrides.debug_name.empty())
if (merged.debug_name != overrides.debug_name) merged.debug_name = overrides.debug_name;
  if (overrides.has_accessible_override())
    merged.accessible = overrides.accessible;

  // Flexbox alignment properties
  if (overrides.justify_content != JustifyContent::FlexStart)
    merged.justify_content = overrides.justify_content;
  if (overrides.align_items != AlignItems::FlexStart)
    merged.align_items = overrides.align_items;
  if (overrides.self_align != SelfAlign::Auto)
    merged.self_align = overrides.self_align;
  if (overrides.flex_wrap != FlexWrap::NoWrap)
    merged.flex_wrap = overrides.flex_wrap;
  if (overrides.debug_wrap)
    merged.debug_wrap = overrides.debug_wrap;

  // Visual modifiers. These were missing, so anything with a registered
  // styling default silently lost its opacity, transform, gap, border,
  // shadows and custom draw callbacks.
  if (overrides.opacity != 1.0f)
    merged.opacity = overrides.opacity;
  if (overrides.scale != 1.0f)
    merged.scale = overrides.scale;
  if (overrides.rotation != 0.0f)
    merged.rotation = overrides.rotation;
  if (overrides.translate_x.value != 0.0f)
    merged.translate_x = overrides.translate_x;
  if (overrides.translate_y.value != 0.0f)
    merged.translate_y = overrides.translate_y;
  if (overrides.flex_gap.value != 0.0f)
    merged.flex_gap = overrides.flex_gap;
  if (overrides.border_config.has_value())
    merged.border_config = overrides.border_config;
  if (overrides.shadow_config.has_value())
    merged.shadow_config = overrides.shadow_config;
  if (overrides.glow_config.has_value())
    merged.glow_config = overrides.glow_config;
  if (overrides.text_shadow_config.has_value())
    merged.text_shadow_config = overrides.text_shadow_config;
  if (overrides.text_effects_config.has_value())
    merged.text_effects_config = overrides.text_effects_config;
  if (overrides.on_draw_bg)
    merged.on_draw_bg = overrides.on_draw_bg;
  if (overrides.on_draw_fg)
    merged.on_draw_fg = overrides.on_draw_fg;
  if (overrides.on_draw_over)
    merged.on_draw_over = overrides.on_draw_over;
  if (overrides.on_submit)
    merged.on_submit = overrides.on_submit;
  if (overrides.gradient.has_value())
    merged.gradient = overrides.gradient;
  // Lines replace across layers rather than piling up: a caller naming
  // any has said what this widget's strokes are, defaults included.
  if (!overrides.lines.empty())
    merged.lines = overrides.lines;

  // Size constraints
  if (overrides.min_width.dim != Dim::None)
    merged.min_width = overrides.min_width;
  if (overrides.max_width.dim != Dim::None)
    merged.max_width = overrides.max_width;
  if (overrides.min_height.dim != Dim::None)
    merged.min_height = overrides.min_height;
  if (overrides.max_height.dim != Dim::None)
    merged.max_height = overrides.max_height;

  // Clipping, overflow and scaling
  if (overrides.clip_children)
    merged.clip_children = true;
  if (overrides.draggable_children)
    merged.draggable_children = true;
  if (overrides.scaling_mode.has_value())
    merged.scaling_mode = overrides.scaling_mode;
  if (overrides.overflow_x != Overflow::Visible)
    merged.overflow_x = overrides.overflow_x;
  if (overrides.overflow_y != Overflow::Visible)
    merged.overflow_y = overrides.overflow_y;
  if (overrides.scrollbar_gutter)
    merged.scrollbar_gutter = true;

  // Colour and corner detail
  if (overrides.hover_color.has_value())
    merged.hover_color = overrides.hover_color;
  if (overrides.skip_hover_override.has_value())
    merged.skip_hover_override = overrides.skip_hover_override;
  if (overrides.bg_inset.has_value())
    merged.bg_inset = overrides.bg_inset;
  // Defaults true, so only a caller turning it off can be detected.
  if (!overrides.auto_text_color)
    merged.auto_text_color = false;
  if (overrides.roundness.has_value())
    merged.roundness = overrides.roundness;
  if (overrides.segments.has_value())
    merged.segments = overrides.segments;
  if (overrides.bevel_config.has_value())
    merged.bevel_config = overrides.bevel_config;
  if (overrides.nine_slice_config.has_value())
    merged.nine_slice_config = overrides.nine_slice_config;

  // Text detail
  if (overrides.text_overflow != TextOverflow::Clip)
    merged.text_overflow = overrides.text_overflow;
  if (overrides.letter_spacing.has_value())
    merged.letter_spacing = overrides.letter_spacing;
  if (overrides.text_inset.has_value())
    merged.text_inset = overrides.text_inset;
  if (overrides.text_x_offset != 0.f || overrides.text_y_offset != 0.f) {
    merged.text_x_offset = overrides.text_x_offset;
    merged.text_y_offset = overrides.text_y_offset;
  }
  if (overrides.text_stroke_config.has_value())
    merged.text_stroke_config = overrides.text_stroke_config;
  if (!overrides.styled_label.empty())
    if (merged.styled_label != overrides.styled_label) merged.styled_label = overrides.styled_label;

  // Interaction
  if (overrides.cursor_type.has_value())
    merged.cursor_type = overrides.cursor_type;
  if (overrides.consumes_directional_input)
    merged.consumes_directional_input = true;
  if (overrides.skip_grid_snap)
    merged.skip_grid_snap = true;
  if (overrides.is_internal)
    merged.is_internal = true;

  // Text input and text area
  if (overrides.mask_char.has_value())
    merged.mask_char = overrides.mask_char;
  if (overrides.text_readonly)
    merged.text_readonly = true;
  if (overrides.text_selectable)
    merged.text_selectable = true;
  if (overrides.text_copy_disabled)
    merged.text_copy_disabled = true;
  if (overrides.text_cut_disabled)
    merged.text_cut_disabled = true;
  if (overrides.text_paste_disabled)
    merged.text_paste_disabled = true;
  if (!overrides.text_escape_blurs)
    merged.text_escape_blurs = false;
  if (!overrides.placeholder.empty())
    if (merged.placeholder != overrides.placeholder) merged.placeholder = overrides.placeholder;
  if (overrides.placeholder_color.has_value())
    merged.placeholder_color = overrides.placeholder_color;
  if (overrides.text_area_line_height.has_value())
    merged.text_area_line_height = overrides.text_area_line_height;
  // Defaults true; see auto_text_color.
  if (!overrides.text_area_word_wrap)
    merged.text_area_word_wrap = false;
  if (overrides.text_area_max_lines != 0)
    merged.text_area_max_lines = overrides.text_area_max_lines;
  if (overrides.text_area_auto_grow)
    merged.text_area_auto_grow = true;
  if (overrides.text_area_submit_on_enter)
    merged.text_area_submit_on_enter = true;
  if (overrides.text_area_single_line)
    merged.text_area_single_line = true;
  if (overrides.virtual_list_overscan != VIRTUAL_LIST_OVERSCAN_DEFAULT)
    merged.virtual_list_overscan = overrides.virtual_list_overscan;

  // Indicator glyphs
  if (overrides.checkbox_checked_indicator.has_value())
    if (merged.checkbox_checked_indicator != overrides.checkbox_checked_indicator) merged.checkbox_checked_indicator = overrides.checkbox_checked_indicator;
  if (overrides.checkbox_unchecked_indicator.has_value())
    if (merged.checkbox_unchecked_indicator != overrides.checkbox_unchecked_indicator)
      merged.checkbox_unchecked_indicator = overrides.checkbox_unchecked_indicator;
  if (overrides.slider_style.has_value())
    merged.slider_style = overrides.slider_style;
  if (overrides.toggle_on_indicator.has_value())
    if (merged.toggle_on_indicator != overrides.toggle_on_indicator) merged.toggle_on_indicator = overrides.toggle_on_indicator;
  if (overrides.toggle_off_indicator.has_value())
    if (merged.toggle_off_indicator != overrides.toggle_off_indicator) merged.toggle_off_indicator = overrides.toggle_off_indicator;
  if (overrides.dropdown_open_indicator.has_value())
    if (merged.dropdown_open_indicator != overrides.dropdown_open_indicator) merged.dropdown_open_indicator = overrides.dropdown_open_indicator;
  if (overrides.dropdown_closed_indicator.has_value())
    if (merged.dropdown_closed_indicator != overrides.dropdown_closed_indicator) merged.dropdown_closed_indicator = overrides.dropdown_closed_indicator;

  // Button and icon
  if (overrides.button_variant != ButtonVariant::Filled)
    merged.button_variant = overrides.button_variant;
  if (overrides.icon_texture.has_value())
    merged.icon_texture = overrides.icon_texture;
  if (overrides.icon_source_rect.has_value())
    merged.icon_source_rect = overrides.icon_source_rect;
  if (overrides.icon_position != IconPosition::Left)
    merged.icon_position = overrides.icon_position;
  if (overrides.icon_size.has_value())
    merged.icon_size = overrides.icon_size;

  if (!overrides.extensions.empty())
    merged.extensions = overrides.extensions;
  if (overrides.unit_motion.has_value())
    merged.unit_motion = overrides.unit_motion;
  if (overrides.blur != 0.f)
    merged.blur = overrides.blur;
  if (overrides.shader)
    merged.shader = overrides.shader;
  if (overrides.blend_mode.has_value())
    merged.blend_mode = overrides.blend_mode;
  if (overrides.origin_x != 0.5f || overrides.origin_y != 0.5f) {
    merged.origin_x = overrides.origin_x;
    merged.origin_y = overrides.origin_y;
  }

  // TODO: this list is hand-maintained, so a field added to ComponentConfig
  // is dropped here until someone notices. 43 of 86 were, for long enough
  // that a downstream slide-in silently did nothing. Replace it with a
  // set-flag per field, written by the with_* setters, so the merge is a
  // loop over flags and a new field cannot be forgotten.
  // config_size_test guards the list until then.
  return *this;
}

AH_DEF ComponentConfig ComponentConfig::apply_overrides(
    const ComponentConfig &overrides) const {
  ComponentConfig merged = *this;
  merged.apply_overrides_from(overrides);
  return merged;
}

AH_DEF ComponentConfig ComponentConfig::inherit_from(
    const ComponentConfig &parent, std::string_view debug_name) {
  ComponentConfig result;
  result.with_debug_name(debug_name).apply_inheritable_from(parent);
  return result;
}

AH_DEF ComponentConfig &ComponentConfig::apply_inheritable_from(
    const ComponentConfig &parent) {
  label_alignment = parent.label_alignment;
  disabled = parent.disabled;
  hidden = parent.hidden;
  skip_when_tabbing = parent.skip_when_tabbing;
  select_on_focus = parent.select_on_focus;
  click_activation = parent.click_activation;
  if (font_name != parent.font_name) font_name = parent.font_name;
  font_weight = parent.font_weight;
  font_size = parent.font_size;
  font_size_explicitly_set = parent.font_size_explicitly_set;
  font_size_is_default = parent.font_size_is_default;
  is_internal = parent.is_internal;
  // Only when the caller actually set one, so untouched configs keep their
  // theme defaults; without this a custom colour on a composite was accepted
  // and silently dropped.
  if (parent.custom_color.has_value()) {
    color_usage = parent.color_usage;
    custom_color = parent.custom_color;
  }
  if (parent.custom_text_color.has_value()) {
    text_color_usage = parent.text_color_usage;
    custom_text_color = parent.custom_text_color;
    auto_text_color = parent.auto_text_color;
  }
  if (parent.placeholder_color.has_value())
    placeholder_color = parent.placeholder_color;
  // Same rule: a composite dropped the caller's edge and corner silently.
  if (parent.roundness.has_value())
    roundness = parent.roundness;
  if (parent.corner_radius.has_value())
    corner_radius = parent.corner_radius;
  if (parent.border_config.has_value())
    border_config = parent.border_config;
  render_layer = std::max(render_layer, parent.render_layer);
  if (parent.image_tint.has_value()) image_tint = parent.image_tint;
  image_alignment = parent.image_alignment.value_or(
      texture_manager::HasTexture::Alignment::Center);
  return *this;
}

AH_DEF ComponentConfig magazine_style() {
  ComponentConfig config;
  config
      .with_padding(Padding{.top = DefaultSpacing::large(),
                            .left = DefaultSpacing::large(),
                            .bottom = DefaultSpacing::large(),
                            .right = DefaultSpacing::large()})
      .with_margin(Margin{.top = DefaultSpacing::medium(),
                          .left = DefaultSpacing::medium(),
                          .bottom = DefaultSpacing::medium(),
                          .right = DefaultSpacing::medium()});
  config.font_size = TypographyScale::base();
  return config;
}

AH_DEF ComponentConfig card_style() {
  ComponentConfig config;
  config
      .with_padding(Padding{.top = DefaultSpacing::medium(),
                            .left = DefaultSpacing::medium(),
                            .bottom = DefaultSpacing::medium(),
                            .right = DefaultSpacing::medium()})
      .with_margin(Margin{.top = DefaultSpacing::small(),
                          .left = DefaultSpacing::small(),
                          .bottom = DefaultSpacing::small(),
                          .right = DefaultSpacing::small()});
  config.font_size = TypographyScale::base();
  return config;
}

AH_DEF ComponentConfig form_style() {
  ComponentConfig config;
  config
      .with_padding(Padding{.top = DefaultSpacing::small(),
                            .left = DefaultSpacing::medium(),
                            .bottom = DefaultSpacing::small(),
                            .right = DefaultSpacing::medium()})
      .with_margin(Margin{.top = DefaultSpacing::tiny(),
                          .left = DefaultSpacing::tiny(),
                          .bottom = DefaultSpacing::tiny(),
                          .right = DefaultSpacing::tiny()});
  config.font_size = TypographyScale::base();
  return config;
}

AH_DEF ComponentConfig auto_spacing() {
  return ComponentConfig{}.apply_automatic_defaults();
}

} // namespace afterhours::ui::imm
