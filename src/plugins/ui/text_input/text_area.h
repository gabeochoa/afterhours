#pragma once

#include "../../input_system.h"
#include "../component_init.h"
#include "../element_result.h"
#include "../entity_management.h"
#include "../rendering.h"
#include "../rounded_corners.h"
#include "../text_measure.h"
#include "glyph_origin.h"
#include "text_area_state.h"
#include "utils.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <functional>

namespace afterhours {
namespace text_input {

using namespace afterhours::ui;
using namespace afterhours::ui::imm;

// Width of `str` in the font the field last rendered with.
//
// Reads the state rather than closing over the frame's locals. The click and
// drag listeners are installed with addComponentIfMissing, so the lambda from
// the FIRST frame is the one that runs for the life of the widget -- anything
// it captured by reference from that frame's stack is dangling by the time a
// real click arrives.
inline float measure_in_field(const HasTextAreaState &s,
                              std::string_view str) {
  auto *fm = EntityHelper::get_singleton_cmp<FontManager>();
  if (!fm || s.render_font_size <= 0.f)
    return static_cast<float>(str.size()) * s.render_font_size * 0.5f;
  return measure_text(fm->get_font(s.render_font_name), std::string(str).c_str(),
                      s.render_font_size, 1.f)
      .x;
}

// The point a pointer event lands on, in the text block's own space.
inline Vector2Type field_local_point(const UIComponent &cmp,
                                     const HasTextAreaState &s,
                                     Vector2Type mouse) {
  const RectangleType fr = cmp.rect();
  // Glyph space, not content space: the line divs sit at the content
  // origin and their glyphs take the inset, so a point measured only
  // against the padding is the inset to the right of the byte under it.
  return Vector2Type{mouse.x - fr.x - cmp.computed_padd[Axis::left] -
                         s.render_text_inset_x + s.scroll_offset_x,
                     mouse.y - fr.y - cmp.computed_padd[Axis::top] +
                         s.scroll_offset_y};
}

/// Creates a multiline text input field (text area).
///
/// @param ctx The UI context
/// @param ep_pair Entity-parent pair for hierarchy
/// @param text Reference to the string that will be edited
/// @param config Component configuration
///
/// Features:
/// - Click to focus, keyboard input when focused
/// - Enter to insert newline (or submit, see with_submit_on_enter)
/// - Up/Down arrows move by VISUAL row, Left/Right by character
/// - Alt/Ctrl+Left/Right move by word; Alt/Ctrl+Backspace/Delete erase a word
/// - Home/End go to the ends of the visual row, not the source line
/// - Mouse wheel scrolls when the content overflows; with wrapping off
///   a horizontal wheel (or Shift+wheel) scrolls sideways, and the
///   view follows the caret along a long line
/// - Click positions the caret; drag, double-click (word) and triple-click
///   (visual row) select; Shift+click and Shift+any movement extend
/// - Cut/copy/paste, select-all and undo/redo
/// - Visual cursor that blinks when focused
/// - Word wrapping (optional)
/// - Full UTF-8/CJK support
///
/// Configuration:
/// - with_line_height(Size) - Line height, e.g. pixels(18) (default: 20px)
/// - with_word_wrap(bool) - Enable word wrapping (default: true)
/// - with_max_lines(size_t) - Maximum lines, 0 = unlimited (default: 0)
/// - with_auto_grow(bool) - Height follows content, capped by max_lines
/// - with_submit_on_enter(bool) - Enter submits, Shift+Enter breaks the line
/// - with_single_line(bool) - One row: Enter submits, breaks become spaces
///
/// Usage:
/// ```cpp
/// std::string message;
/// if (text_area(ctx, mk(parent), message,
///               ComponentConfig{}
///                   .with_size(ComponentSize{pixels(300), pixels(100)})
///                   .with_line_height(pixels(18))
///                   .with_max_lines(5))) {
///   // Text was changed
/// }
/// ```
///
/// A chat composer that grows to five lines and sends on Enter:
/// ```cpp
/// auto res = text_area(ctx, mk(parent), draft,
///                      ComponentConfig{}
///                          .with_size(ComponentSize{percent(1.f), pixels(36)})
///                          .with_auto_grow()
///                          .with_max_lines(5)
///                          .with_submit_on_enter());
/// if (res.submitted()) { /* send draft, with live state in scope */ }
/// ```
/// submitted() mirrors with_on_submit exactly, so it inherits this
/// widget's Enter rules rather than inventing its own: by default Enter
/// breaks the line and nothing submits, with_submit_on_enter() submits on
/// Enter and breaks on Shift+Enter, and with_single_line() submits on
/// both. There is no Cmd/Ctrl+Enter submit to report, because on_submit
/// doesn't have one either. The bool and changed() still mean the text
/// changed, so a Shift+Enter newline reports changed, not submitted.
ElementResult text_area(HasUIContext auto &ctx, EntityParent ep_pair,
                        std::string &text,
                        ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);
  using InputAction =
      typename std::remove_reference_t<decltype(ctx)>::value_type;

  // Resolve the line height the way fonts are resolved: reading the raw
  // .value of an h720()/percent Size under-measures at any other height.
  float resolution_height = 720.f;
  float resolution_width = 1280.f;
  if (auto *pcr = EntityHelper::get_singleton_cmp<
          window_manager::ProvidesCurrentResolution>()) {
    resolution_height = static_cast<float>(pcr->current_resolution.height);
    resolution_width = static_cast<float>(pcr->current_resolution.width);
  }
  const ScalingMode scaling_mode =
      ctx.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode);
  const float line_height =
      config.text_area_line_height.has_value()
          ? resolve_to_pixels(*config.text_area_line_height,
                              resolution_height, scaling_mode,
                              ctx.theme.ui_scale, resolution_height,
                              resolution_width)
          : ctx.theme.text_area_line_height_ratio > 0.f
                ? ctx.theme.text_area_line_height_ratio *
                      resolve_font_size(config.font_size, resolution_height,
                                        scaling_mode, ctx.theme.ui_scale,
                                        ctx.theme.text_scale,
                                        resolution_height, resolution_width)
                : resolve_to_pixels(pixels(20.f), resolution_height,
                                    scaling_mode, ctx.theme.ui_scale);
  // The caller's padding, honoured per side with the window-share values as
  // the default they already were. It used to be overwritten after
  // inheriting the config, so an explicit padding was discarded rather than
  // honoured or refused, and a composer's text column moved as the window
  // did. The outer row does not also take it.
  const Padding requested_padding = config.padding;
  const bool caller_set_padding =
      requested_padding.top.dim != Dim::None ||
      requested_padding.left.dim != Dim::None ||
      requested_padding.bottom.dim != Dim::None ||
      requested_padding.right.dim != Dim::None;
  if (caller_set_padding)
    config.padding = Padding{};
  const auto side = [](Size asked, Size fallback) {
    return asked.dim == Dim::None ? fallback : asked;
  };
  const Padding field_padding{
      .top = side(requested_padding.top, h720(4)),
      .left = side(requested_padding.left, w1280(6)),
      .bottom = side(requested_padding.bottom, h720(4)),
      .right = side(requested_padding.right, w1280(6))};
  // Top+bottom as resolved, caller or default: auto-grow adds it back or
  // the last line sits under the bottom edge.
  const float vertical_padding =
      resolve_to_pixels(field_padding.top, resolution_height, scaling_mode,
                        ctx.theme.ui_scale, resolution_height,
                        resolution_width) +
      resolve_to_pixels(field_padding.bottom, resolution_height, scaling_mode,
                        ctx.theme.ui_scale, resolution_height,
                        resolution_width);

  // Initialize state
  auto &state = init_state<HasTextAreaState>(
      entity,
      [&](HasTextAreaState &s) {
        s.set_multiline(true);
        // Update area config from component config
        s.area_config.line_height = line_height;
        s.area_config.single_line = config.text_area_single_line;
        s.area_config.word_wrap =
            config.text_area_word_wrap && !config.text_area_single_line;
        s.area_config.max_lines = config.text_area_single_line
                                      ? 1
                                      : config.text_area_max_lines;

        if (s.text() != text)
          replace_text_externally(
              s, text,
              config.text_caret_on_replace == CaretOnReplace::End
                  ? CaretPlacement::End
                  : CaretPlacement::Keep);
        s.changed_since = false;
      },
      text);

  auto &submit_state = entity.template addComponentIfMissing<IsSubmittable>();
  submit_state.submitted = false;

  state.readonly = config.text_readonly;
  state.disabled = config.disabled;
  state.copy_disabled = config.text_copy_disabled;
  state.cut_disabled = config.text_cut_disabled;
  state.paste_disabled = config.text_paste_disabled;
  // Neither is this widget's to claim. Masking is text_input's, and Escape
  // here has always belonged to whatever encloses the field: modal asks the
  // state whether Escape blurs before it closes itself, and one state for
  // both widgets would otherwise have a text area answer yes and swallow
  // the press for good.
  state.masked = false;
  state.escape_blurs = false;
  state.apply_config_max_length(config.max_length);

  // Edits queued from outside the UI -- a native Edit menu knows the focused
  // entity, not `text`. This is the only place both are in scope with the
  // host replacement above already synced and this frame's flags applied, and
  // the wrap below measures the result, so a menu paste lays out the frame it
  // lands rather than the one after.
  consume_queued_edit_commands(entity, state, text);

  if (state.disabled) {
    config.opacity = std::min(config.opacity, ctx.theme.disabled_opacity);
  }

  // Apply default size if not set
  if (config.size.is_default) {
    config.size = config.text_area_single_line
                      ? ComponentSize(pixels(200),
                                      native_px(line_height + vertical_padding))
                      : ComponentSize(pixels(200), pixels(100));
  }

  // Auto-grow uses the PREVIOUS frame's wrap, which is the only one that
  // exists while the tree is being built. It converges in a frame, the same
  // deal text_input's height-derived font size makes.
  if (config.text_area_auto_grow) {
    // capped_rows(), not a local copy of it: the accessor callers size
    // their own chrome with has to be this arithmetic, cap included.
    // Line height and padding are screen pixels already.
    config.size.y_axis = native_px(static_cast<float>(state.capped_rows()) *
                                    line_height +
                                vertical_padding);
  }

  // As text_input: the bevel is the field's, or the opaque field covers it.
  const auto requested_bevel = config.bevel_config;
  config.bevel_config.reset();

  config.flex_direction = FlexDirection::Column;
  init_component(ctx, ep_pair, config, ComponentType::TextInput, false,
                 "text_area");

  auto base_corners = RoundedCorners(
      config.rounded_corners.value_or(ctx.theme.rounded_corners));

  // Create the text area container
  auto field_config =
      ComponentConfig::inherit_from(config, "text_area_field")
          .with_size(config.size)
          .with_scaling_mode(entity.template get<UIComponent>().resolved_scaling_mode)
          .with_background(Theme::Usage::Secondary)
          .with_rounded_corners(base_corners)
          .with_alignment(TextAlignment::Left)
          .with_padding(field_padding)
          // Lines past the bottom of a fixed-height field must not paint
          // over whatever sits below it.
          .with_overflow(Overflow::Hidden)
          .with_select_on_focus(false)
          .with_render_layer(config.render_layer + 1);
  // A caller's background (with_custom_background / with_transparent_bg)
  // replaces the default fill, as it does on text_input; the hardcoded
  // Secondary used to win over both.
  if (config.color_usage == Theme::Usage::Custom &&
      config.custom_color.has_value())
    field_config.with_custom_background(config.custom_color.value());
  if (!field_config.has_border() && !requested_bevel)
    field_config.with_border(ctx.theme.control_border(ctx.theme.secondary),
                             1.f);
  if (requested_bevel)
    field_config.with_bevel(*requested_bevel);
  auto field_result = div(ctx, detail::text_field_pair(entity), field_config);

  auto &field_entity = field_result.ent();
  field_entity.template addComponentIfMissing<ConsumesDirectionalInput>();
  entity.template addComponentIfMissing<FocusProxy>().target = field_entity.id;
  auto &field_cmp = field_entity.template get<UIComponent>();

  // Calculate viewport dimensions
  // Use computed (resolved) values, with fallback to config size on first frame
  // Default padding estimate: ~8px vertical, ~12px horizontal at 720p baseline
  // Auto-grow already fixed the height for THIS frame, so use it rather than
  // last frame's computed value: that one is a row behind, and a viewport a
  // row too short scrolls a field that fits its content perfectly.
  // Screen pixels, like computed[]: the raw number is a fraction for h720
  // and a full-size-stage number for design units.
  const auto configured = [&](const Size &size, float dimension) {
    return resolves_without_tree(size.dim)
               ? resolve_to_pixels(size, dimension,
                                   field_cmp.resolved_scaling_mode,
                                   ctx.theme.ui_scale, resolution_height,
                                   resolution_width)
               : 0.f;
  };
  float computed_height = config.text_area_auto_grow
                              ? configured(config.size.y_axis,
                                           resolution_height)
                          : field_cmp.computed[Axis::Y] > 0
                              ? field_cmp.computed[Axis::Y]
                              : configured(config.size.y_axis,
                                           resolution_height);
  float computed_width = field_cmp.computed[Axis::X] > 0
                             ? field_cmp.computed[Axis::X]
                             : configured(config.size.x_axis, resolution_width);
  float pad_y = field_cmp.computed_padd[Axis::Y] > 0
                    ? field_cmp.computed_padd[Axis::Y]
                    : 8.f; // Fallback padding
  float pad_x = field_cmp.computed_padd[Axis::X] > 0
                    ? field_cmp.computed_padd[Axis::X]
                    : 12.f; // Fallback padding
  float viewport_height = std::max(computed_height - pad_y, line_height);
  float viewport_width = std::max(computed_width - pad_x, 50.f);

  std::string display_text = state.text();

  // Resolve the font up front: the wrap has to measure with the same face and
  // size the lines are drawn at, or text breaks somewhere other than where it
  // is painted.
  const std::string font_name = config.font_name == UIComponent::UNSET_FONT
                                    ? UIComponent::DEFAULT_FONT
                                    : config.font_name;
  float screen_height = 720.f;
  float screen_width = 1280.f;
  if (auto *pcr = EntityHelper::get_singleton_cmp<
          window_manager::ProvidesCurrentResolution>()) {
    screen_height = static_cast<float>(pcr->current_resolution.height);
    screen_width = static_cast<float>(pcr->current_resolution.width);
  }
  const float resolved_font_size =
      resolve_font_size(config.font_size, screen_height,
                        field_cmp.resolved_scaling_mode, ctx.theme.ui_scale,
                        ctx.theme.text_scale, screen_height, screen_width);
  // Published for the listeners, which cannot see any of this by the time they
  // run. area_config.line_height is already refreshed in init_state above.
  state.render_font_name = font_name;
  state.render_font_size = resolved_font_size;
  const Vector2Type text_inset = resolve_text_inset(ctx.theme, config.text_inset);
  state.render_text_inset_x = text_inset.x;

  // Wrap through the same primitive both renderers use, so an edited line
  // breaks exactly where a drawn one does. Without a font manager (headless)
  // fall back to the harness's approximation rather than laying out nothing.
  auto *font_manager = EntityHelper::get_singleton_cmp<FontManager>();
  auto line_width = [&](std::string_view s) -> float {
    if (!font_manager)
      return static_cast<float>(s.size()) * resolved_font_size * 0.5f;
    return measure_text_line(std::string(s), font_name, resolved_font_size,
                             1.f)
        .x;
  };
  const uint64_t measure_key = TextMeasureCache::compute_hash(
      std::format("{}", measure_memo::generation()), font_name,
      resolved_font_size, 1.f);
  // The padding is already out of viewport_width; the inset the renderer
  // reserves inside each line div is not, and wrapping to the wider number
  // breaks a line somewhere other than where it is painted.
  const float wrap_width =
      (config.text_area_word_wrap && !config.text_area_single_line)
          ? std::max(0.f, viewport_width - 2.f * text_inset.x)
          : 0.f;
  state.layout_cache.rebuild(display_text, wrap_width, line_height,
                             line_width, measure_key);
  const auto &vlines = state.layout_cache.lines();

  // Rows are VISUAL from here down: with wrapping on, one source line can
  // occupy several, and a caret that counted source lines would drift a row
  // further off with every wrap above it.
  const size_t cursor_row =
      state.layout_cache.line_at_offset(state.cursor_position);

  // Update focus state
  if (!state.disabled) {
    field_entity.template addComponentIfMissing<InFocusCluster>();
  }
  bool field_has_focus = ctx.has_focus(field_entity.id);
  bool parent_has_focus = ctx.has_focus(entity.id);
  const bool gained_focus = !state.is_focused && (field_has_focus || parent_has_focus);
  state.is_focused = !state.disabled && (field_has_focus || parent_has_focus);
  // text_input reads this to tell a focus it just gained from one it already
  // had, and selects everything on the former. A field that was focused here
  // and shrinks back to one row has not just gained anything.
  state.was_focused = state.is_focused;

  // The focused border text_input has always had, from the same resolver,
  // so the two widgets can't answer a theme differently.
  if (state.is_focused) {
    if (const auto border = config.resolved_text_focus_border(ctx.theme)) {
      field_entity.template addComponentIfMissing<HasBorder>();
      field_entity.template get<HasBorder>().border = *border;
    }
  }

  // Sideways scrolling exists only with wrapping off (single-line mode
  // included): a wrapped row fits by construction, and an offset left
  // over from before wrapping was turned on must not strand the text.
  const bool horizontal_scroll = wrap_width == 0.f;
  const float glyph_viewport_width =
      std::max(0.f, viewport_width - text_inset.x);
  if (!horizontal_scroll)
    state.scroll_offset_x = 0.f;
  // Where the caret sits in its row, in content pixels. The follow, the
  // caret div and the visibility test below all read this one answer.
  const auto caret_content_x = [&]() {
    const std::string row_text = state.layout_cache.line_text(
        state.text(),
        state.layout_cache.line_at_offset(state.cursor_position));
    const size_t col =
        state.layout_cache.column_at_offset(state.cursor_position);
    return line_width(
        std::string_view(row_text).substr(0, std::min(col, row_text.size())));
  };
  if (gained_focus || state.last_scroll_cursor_position != state.cursor_position ||
      state.last_scroll_layout_version != state.last_layout_version) {
    state.ensure_cursor_visible_at_row(cursor_row, viewport_height, vlines.size());
    if (horizontal_scroll)
      state.ensure_cursor_visible_x(caret_content_x(), glyph_viewport_width,
                                    state.layout_cache.max_width());
  }
  state.last_scroll_cursor_position = state.cursor_position;
  state.last_scroll_layout_version = state.last_layout_version;
  state.scroll_offset_y = std::clamp(
      state.scroll_offset_y, 0.f,
      std::max(0.f, static_cast<float>(vlines.size()) * line_height - viewport_height));
  if (horizontal_scroll)
    state.clamp_scroll_x(glyph_viewport_width, state.layout_cache.max_width());

  // Wheel scrolling. Works on hover rather than focus, which is what a wheel
  // over a box is expected to do. It claims what it can use from the frame's
  // remainder and leaves the rest, so a draft longer than its box no longer
  // moves the transcript behind it as well, and a field at its end -- or one
  // whose content fits -- hands the whole notch outward. The comment here
  // used to claim the wheel was consume-once; it was not, on either backend.
  {
    const float max_scroll =
        std::max(0.f, static_cast<float>(vlines.size()) * line_height -
                          viewport_height);
    const float max_scroll_x =
        horizontal_scroll ? HasTextAreaState::max_scroll_x(
                                glyph_viewport_width, state.layout_cache.max_width())
                          : 0.f;
    const RectangleType fr = field_cmp.rect();
    const bool hovered = ctx.mouse.pos.x >= fr.x &&
                         ctx.mouse.pos.x <= fr.x + fr.width &&
                         ctx.mouse.pos.y >= fr.y &&
                         ctx.mouse.pos.y <= fr.y + fr.height;
    if ((max_scroll > 0.f || max_scroll_x > 0.f) && hovered &&
        !state.disabled && ctx.is_input_allowed(field_entity.id) &&
        line_height > 0.f) {
      const auto remaining = input::wheel_remaining();
      Vector2Type wheel{remaining.x, remaining.y};
      // The same Shift+wheel spelling scroll views use. The claim still
      // goes back in the axis the wheel arrived on, so what this field
      // cannot use chains outward as the same notch.
      const bool shifted = wheel.x == 0.f && max_scroll_x > 0.f &&
                           (input::get_current_modifiers() &
                            input::KeyChord::MOD_SHIFT);
      if (shifted)
        wheel = {wheel.y, 0.f};
      const auto take = [&](float delta, float &offset, float limit) {
        if (delta == 0.f || limit <= 0.f)
          return 0.f;
        const float reached =
            std::clamp(offset - delta * line_height, 0.f, limit);
        const float used = (offset - reached) / line_height;
        offset = reached;
        return used;
      };
      const float used_x = take(wheel.x, state.scroll_offset_x, max_scroll_x);
      const float used_y = take(wheel.y, state.scroll_offset_y, max_scroll);
      (void)input::claim_wheel(shifted ? input::MousePosition{0.f, used_x}
                                        : input::MousePosition{used_x, used_y});
    }
  }

  // Calculate first visible line
  size_t first_visible_line =
      static_cast<size_t>(state.scroll_offset_y / line_height);
  size_t visible_line_count =
      static_cast<size_t>(std::ceil(
          (viewport_height + std::fmod(state.scroll_offset_y, line_height)) / line_height));

  // An empty field shows its placeholder in place of its single blank
  // line, in the muted colour text_input uses.
  const bool show_placeholder =
      display_text.empty() && !config.placeholder.empty();

  // Render each visible line as a separate div with fixed height
  // This prevents auto-scaling which would make text fill the entire container
  for (size_t i = first_visible_line;
       i < vlines.size() && i < first_visible_line + visible_line_count; ++i) {
    size_t line_idx = i - first_visible_line;
    std::string row = state.layout_cache.line_text(display_text, i);
    const bool placeholder_row = show_placeholder && i == 0;
    std::string line_text =
        placeholder_row ? config.placeholder
                        : (row.empty() ? " " : row); // Space prevents zero-height

    const float row_scale =
        field_cmp.resolved_scaling_mode == ScalingMode::Adaptive
            ? ctx.theme.ui_scale
            : 1.f;
    ComponentConfig line_config;
    if (config.text_inset.has_value())
      line_config.with_text_inset(config.text_inset->x, config.text_inset->y);
    div(ctx, mk(field_entity, static_cast<int>(line_idx)),
        line_config
            .with_label(line_text)
            .with_scaling_mode(field_cmp.resolved_scaling_mode)
            .with_size(ComponentSize{percent(1.f),
                                     pixels(line_height / row_scale)})
            .with_font(config.font_name == UIComponent::UNSET_FONT
                           ? UIComponent::DEFAULT_FONT
                           : config.font_name,
                       config.font_size)
            .with_custom_text_color(placeholder_row
                                        ? config.placeholder_color.value_or(
                                              ctx.theme.font_muted)
                                        : config.custom_text_color.value_or(
                                              ctx.theme.font))
            .with_alignment(TextAlignment::Left)
            // Resolved pixels, divided by what adaptive layout
            // will multiply them by, as the height above is.
            .with_text_offset(-state.scroll_offset_x, 0.f)
            .with_translate(0.f, -std::fmod(state.scroll_offset_y, line_height) /
                                     row_scale)
            .with_skip_tabbing(true)
            .with_render_layer(config.render_layer + 2)
            .with_debug_name(placeholder_row ? "text_area_placeholder"
                                             : "text_area_line"));
  }

  // Selection highlight: one band per visual row the range touches, so a
  // selection across a wrapped paragraph reads as a block rather than a
  // single rect spanning rows it does not cover. Content coordinates: the
  // line divs already sit at the content origin, so the only thing between
  // it and the glyphs is the inset. The padding used to be added here as
  // well, which layout had already applied.
  const float field_scale = resolved_scale(field_cmp, ctx.theme);
  if (state.is_focused && state.has_selection()) {
    // Distinct translucent tint rather than theme.accent, which can equal the
    // text colour and make the selected text unreadable.
    const Color sel_color =
        config.text_selection_color.value_or(ctx.theme.selection);
    int sel_key = 2000;
    for (const RectangleType &r : selection_rects(
             state.layout_cache, display_text, state.selection_start(),
             state.selection_end(),
             Vector2Type{text_inset.x - state.scroll_offset_x,
                          -state.scroll_offset_y}, line_height,
             line_width)) {
      // Rows scrolled out of the viewport are skipped rather than clamped, so
      // a partially-scrolled selection does not smear along the top edge.
      if (r.y + r.height <= 0.f || r.y >= viewport_height ||
          r.x + r.width <= 0.f || r.x >= viewport_width)
        continue;
      auto &band = div(ctx, mk(field_entity, sel_key++),
                       ComponentConfig()
                           .with_scaling_mode(field_cmp.resolved_scaling_mode)
                           .with_custom_background(sel_color)
                           .with_corner_radius(0)
                           .with_absolute_position()
                           .with_skip_tabbing(true)
                           .with_skip_grid_snap()
                           .with_debug_name("text_area_selection")
                           .with_render_layer(config.render_layer + 5))
                       .ent();
      place_resolved(band,
                     RectangleType{r.x, r.y, std::max(r.width, 2.f * field_scale),
                                   r.height},
                     field_scale);
    }
  }

  // Render cursor when focused, centred in its line and on its glyph edge.
  if (state.is_focused) {
    const bool show_cursor =
        update_blink(state, ctx.dt > 0.f ? ctx.dt : (1.f / 60.f));
    const float cursor_height =
        std::max(line_height * 0.8f, 12.f * field_scale);
    float cursor_x = text_inset.x;
    // Measured through the same line_width the wrap used, so the caret lands
    // on the break the text actually took. No clamp at the field's right
    // edge: the field clips, and a clamped caret is a caret off its glyph.
    cursor_x += caret_content_x() - state.scroll_offset_x;
    const float cursor_y = static_cast<float>(cursor_row) * line_height -
                           state.scroll_offset_y +
                           (line_height - cursor_height) / 2.f;
    const float caret_width =
        config.text_caret_width.value_or(ctx.theme.caret_width) * field_scale;
    if (cursor_row >= first_visible_line &&
        cursor_row < first_visible_line + visible_line_count &&
        cursor_x + caret_width > 0.f && cursor_x < viewport_width) {
      auto &caret = div(ctx, mk(field_entity, 1000),
                        ComponentConfig()
                            .with_scaling_mode(field_cmp.resolved_scaling_mode)
                            .with_custom_background(
                                config.text_caret_color.value_or(
                                    ctx.theme.caret.value_or(
                                        config.custom_text_color.value_or(
                                            ctx.theme.font))))
                            .with_corner_radius(0)
                            .with_absolute_position()
                            .with_opacity(show_cursor ? 1.0f : 0.0f)
                            .with_skip_tabbing(true)
                            .with_debug_name("text_area_cursor")
                            .with_render_layer(config.render_layer + 10))
                        .ent();
      place_resolved(caret,
                     RectangleType{cursor_x, cursor_y,
                                   caret_width,
                                   cursor_height},
                     field_scale);
    }
  }

  // Click to focus AND position the caret. Clicking used to only focus, so
  // there was no way to put the cursor anywhere but where typing left it.
  // Refreshed, not installed once: see text_input's listener.
  field_entity.template addComponentIfMissing<HasClickListener>(
                          [](Entity &) {})
      .cb = [&ctx](Entity &ent) {
        HasTextAreaState *sp = state_for_field<HasTextAreaState>(ent);
        if (!sp || !sp->multiline)
          return;
        auto &s = *sp;
        if (s.disabled)
          return;
        ctx.set_focus(ent.id);
        auto &cmp = ent.get<UIComponent>();
        const auto measure = [&s](std::string_view t) {
          return measure_in_field(s, t);
        };
        const Vector2Type local = field_local_point(cmp, s, ctx.mouse.pos);
        const std::string txt = s.text();
        const size_t at =
            offset_at_point(s.layout_cache, txt, local,
                            s.area_config.line_height, measure);

        const bool shift = input::is_key_down(keys::LEFT_SHIFT) ||
                           input::is_key_down(keys::RIGHT_SHIFT);

        // Double click selects the word, triple selects the visual row.
        const float now = static_cast<float>(graphics::get_time());
        const size_t moved = at > s.last_click_pos ? at - s.last_click_pos
                                                   : s.last_click_pos - at;
        if (s.last_click_time >= 0.f &&
            (now - s.last_click_time) < text_selection::kMultiClickTime &&
            moved <= text_selection::kMultiClickDist)
          s.click_count++;
        else
          s.click_count = 1;
        s.last_click_time = now;
        s.last_click_pos = at;

        if (s.click_count >= 3) {
          const auto &l =
              s.layout_cache.line(s.layout_cache.line_at_offset(at));
          s.selection_anchor = l.source_offset;
          s.cursor_position = std::min(l.end_offset(), s.text_size());
          s.click_count = 0;
        } else if (s.click_count == 2) {
          auto [ws, we] = select_word_at(txt, at);
          s.selection_anchor = ws;
          s.cursor_position = we;
        } else {
          if (shift) {
            if (!s.selection_anchor)
              s.selection_anchor = s.cursor_position;
          } else {
            s.clear_selection();
          }
          s.cursor_position = at;
        }
        reset_preferred_column(s);
        reset_blink(s);
      };

  // Drag to extend the selection. The anchor is set on the press above; this
  // only moves the cursor end, and only while the button is actually held --
  // HasDragListener keeps firing after the pointer leaves the field, which is
  // what lets a drag run off the bottom and keep selecting.
  field_entity.template addComponentIfMissing<HasDragListener>([](Entity &) {})
      .cb = [&ctx](Entity &ent) {
        HasTextAreaState *sp = state_for_field<HasTextAreaState>(ent);
        // text_input installs no drag listener, so this one outlives a field
        // that shrank back to one row and has to know to keep its hands off.
        if (!sp || !sp->multiline)
          return;
        auto &s = *sp;
        if (s.disabled || !ctx.mouse.left_down)
          return;
        // HandleDrags fires on the press too, not just on movement. Without
        // this, the drag that follows a double-click immediately collapses the
        // word it selected back to the point under the pointer.
        if (!ctx.mouse.press_moved)
          return;
        auto &cmp = ent.get<UIComponent>();
        const auto measure = [&s](std::string_view t) {
          return measure_in_field(s, t);
        };
        const Vector2Type local = field_local_point(cmp, s, ctx.mouse.pos);
        const size_t at =
            offset_at_point(s.layout_cache, s.text(), local,
                            s.area_config.line_height, measure);
        if (!s.selection_anchor)
          s.selection_anchor = s.cursor_position;
        s.cursor_position = at;
        reset_blink(s);
      };

  // Handle input when focused
  if (state.is_focused) {
    bool text_changed = false;
    const bool editable = !state.readonly;

    // Clipboard, undo/redo and select-all are identical to text_input's, so
    // they run through the shared helper rather than a second copy.
    if (handle_clipboard_and_undo(ctx, state, editable))
      text_changed = true;

    // Shift held during any movement extends the selection; without it,
    // moving collapses. Wraps every navigation below.
    const bool shift_held = input::is_key_down(keys::LEFT_SHIFT) ||
                            input::is_key_down(keys::RIGHT_SHIFT);
    const auto navigate = [&](auto move_fn) {
      state.last_scroll_cursor_position.reset();
      if (shift_held && !state.selection_anchor)
        state.selection_anchor = state.cursor_position;
      move_fn();
      if (!shift_held)
        state.clear_selection();
      reset_blink(state);
    };

    // Character input replaces the selection, which is what makes typing over
    // a selection work at all.
    for (int key = input::get_char_pressed(); key > 0;
         key = input::get_char_pressed()) {
      if (!editable)
        continue;
      state.push_undo_snapshot();
      if (state.has_selection())
        delete_selection(state);
      if (insert_char(state, key)) {
        state.clear_selection();
        reset_blink(state);
        reset_preferred_column(state);
        state.rebuild_line_index();
        text_changed = true;
      }
    }
    if (!editable)
      while (input::get_char_pressed() > 0) {
      }

    // Enter. A chat composer wants Enter to send and Shift+Enter to break the
    // line; a plain text area wants Enter to break. Off by default, so the
    // long-standing behaviour is what you get unless you ask otherwise.
    if (ctx.pressed(InputAction::WidgetPress)) {
      const bool shift = input::is_key_down(keys::LEFT_SHIFT) ||
                         input::is_key_down(keys::RIGHT_SHIFT);
      const bool wants_newline = !config.text_area_single_line &&
                                 (!config.text_area_submit_on_enter || shift);
      if (wants_newline) {
        if (editable) {
          state.push_undo_snapshot();
          if (state.has_selection())
            delete_selection(state);
          if (insert_newline(state)) {
            state.clear_selection();
            reset_blink(state);
            text_changed = true;
          }
        }
      } else {
        submit_state.submitted = true;
        if (entity.template has<HasTextInputListener>()) {
          if (auto &listener = entity.template get<HasTextInputListener>();
              listener.on_submit)
            listener.on_submit(entity);
        }
        if (config.on_submit) {
          const std::string submitted_text = state.text();
          config.on_submit(submitted_text);
        }
      }
    }

    if (editable) {
      auto after_delete = [&](bool did) {
        if (!did)
          return;
        state.rebuild_line_index();
        reset_preferred_column(state);
        reset_blink(state);
        text_changed = true;
      };
      // Word-level delete (Alt/Ctrl+Backspace, Alt/Ctrl+Delete). Guarded on the
      // action existing so an app with a smaller enum still compiles, the same
      // way text_input does it.
      {
        if (text_action_pressed<InputAction>(ctx, "TextDeleteWordBack", true))
          after_delete(delete_word_before_cursor(state));
      }
      {
        if (text_action_pressed<InputAction>(ctx, "TextDeleteWordForward",
                                            true))
          after_delete(delete_word_after_cursor(state));
      }
      {
        if (text_action_pressed<InputAction>(ctx, "TextDeleteLineBack", true))
          after_delete(delete_to_line_start(state));
      }
      {
        if (text_action_pressed<InputAction>(ctx, "TextDeleteLineForward",
                                            true))
          after_delete(delete_to_line_end(state));
      }

      // Backspace and Delete take the selection when there is one, rather than
      // one character next to the caret.
      if (text_action_pressed<InputAction>(ctx, "TextBackspace", true)) {
        state.push_undo_snapshot();
        const bool did = state.has_selection()
                             ? delete_selection(state)
                             : delete_before_cursor_multiline(state);
        if (did) {
          state.rebuild_line_index();
          reset_preferred_column(state);
          reset_blink(state);
          text_changed = true;
        }
      }
      if (text_action_pressed<InputAction>(ctx, "TextDelete", true)) {
        state.push_undo_snapshot();
        const bool did = state.has_selection()
                             ? delete_selection(state)
                             : delete_at_cursor_multiline(state);
        if (did) {
          state.rebuild_line_index();
          reset_preferred_column(state);
          reset_blink(state);
          text_changed = true;
        }
      }
    }

    // Home/End act on the VISUAL row, not the source line: on a wrapped
    // paragraph the source version jumps to the far end of the paragraph
    // rather than the end of the row you can see.
    if (text_action_pressed<InputAction>(ctx, "TextHome", true))
      navigate([&] { move_to_visual_line_start(state); });
    if (text_action_pressed<InputAction>(ctx, "TextEnd", true))
      navigate([&] { move_to_visual_line_end(state); });

    // Word-level movement (Alt/Ctrl+Arrow). Unshifted with a selection,
    // they collapse to its near edge first, like Left/Right below and like
    // text_input; only a second press moves a word.
    {
      if (text_action_pressed<InputAction>(ctx, "TextWordLeft", true))
        navigate([&] {
          if (!shift_held && state.has_selection())
            state.cursor_position = state.selection_start();
          else
            move_cursor_word_left(state);
          reset_preferred_column(state);
        });
    }
    {
      if (text_action_pressed<InputAction>(ctx, "TextWordRight", true))
        navigate([&] {
          if (!shift_held && state.has_selection())
            state.cursor_position = state.selection_end();
          else
            move_cursor_word_right(state);
          reset_preferred_column(state);
        });
    }

    // Left/Right. Unshifted with a selection, they collapse to its near edge
    // rather than stepping one character from the caret.
    if (ctx.pressed_or_repeat(InputAction::WidgetLeft))
      navigate([&] {
        if (!shift_held && state.has_selection())
          state.cursor_position = state.selection_start();
        else
          move_cursor_left(state);
        reset_preferred_column(state);
      });
    if (ctx.pressed_or_repeat(InputAction::WidgetRight))
      navigate([&] {
        if (!shift_held && state.has_selection())
          state.cursor_position = state.selection_end();
        else
          move_cursor_right(state);
        reset_preferred_column(state);
      });

    // Up/Down move by VISUAL line: on a wrapped paragraph, moving by source
    // line would jump the whole paragraph at once.
    if (ctx.pressed_or_repeat(InputAction::WidgetUp))
      navigate([&] { move_cursor_visual_row(state, -1, line_width); });
    if (ctx.pressed_or_repeat(InputAction::WidgetDown))
      navigate([&] { move_cursor_visual_row(state, +1, line_width); });

    // Ensure cursor stays visible after any input
    if (text_changed) {
      state.layout_cache.rebuild(state.text(), wrap_width, line_height,
                                 line_width, measure_key);
      state.ensure_cursor_visible_at_row(
          state.layout_cache.line_at_offset(state.cursor_position),
          viewport_height, state.layout_cache.line_count());
      if (horizontal_scroll)
        state.ensure_cursor_visible_x(caret_content_x(), glyph_viewport_width,
                                      state.layout_cache.max_width());
    }
  }

  // Publish what was built (TextAreaGeometry). After the input block, so a
  // keystroke's wrap is the one reported. Rows come from the state's own
  // accessors and the origin from the inset the caret and bands above used,
  // so the published geometry cannot disagree with either.
  {
    const size_t rows = state.rows();
    const size_t capped = state.capped_rows();
    state.built_geometry = TextAreaGeometry{
        .glyph_origin_x = field_cmp.computed_padd[Axis::left] + text_inset.x,
        .glyph_origin_y = field_cmp.computed_padd[Axis::top] -
                          state.scroll_offset_y +
                          (line_height - resolved_font_size) / 2.f,
        .line_height = line_height,
        .visual_rows = rows,
        .capped_rows = capped,
        .content_height = static_cast<float>(rows) * line_height,
        .height = config.text_area_auto_grow
                      ? static_cast<float>(capped) * line_height +
                            vertical_padding
                      : computed_height,
        .viewport_width = viewport_width,
        .laid_out = field_cmp.computed[Axis::X] > 0.f,
    };
  }

  text = state.text();
  imm::detail::apply_accessibility(entity, config,
                                   AccessibleRole::TextInput, config.label,
                                   state.text());
  entity.template addComponentIfMissing<FocusClusterRoot>();
  return ElementResult::for_text_field(entity, state.changed_since,
                                       submit_state.submitted);
}

} // namespace text_input

// Backward compatibility - expose in ui::imm namespace
namespace ui {
namespace imm {
using afterhours::text_input::text_area;
} // namespace imm
} // namespace ui

} // namespace afterhours
