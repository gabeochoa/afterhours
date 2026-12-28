#pragma once

#include <string>
#include <string_view>

#include "../../clipboard.h"
#include "../../input_system.h"
#include "../../key_codes.h"
#include "../../../graphics.h"
#include "../component_init.h"
#include "../element_result.h"
#include "../entity_management.h"
#include "../rendering.h"
#include "../rounded_corners.h"
#include "controller.h"
#include "state.h"
#include "utils.h"

namespace afterhours {
namespace text_input {

using namespace afterhours::ui;
using namespace afterhours::ui::imm;

// A typo bypasses the host binding and falls back to the library default.
inline constexpr std::string_view optional_editing_actions[] = {
    "TextUndo",      "TextRedo",       "TextCopy",
    "TextCut",       "TextPaste",      "TextWordLeft",
    "TextWordRight", "TextSelectLeft", "TextSelectRight",
    "TextDeleteWordBack", "TextDeleteWordForward",
    "TextDeleteLineBack", "TextDeleteLineForward",
};

template <typename InputAction>
constexpr bool has_editing_action(std::string_view name) {
  return magic_enum::enum_contains<InputAction>(name);
}

template <typename InputAction> inline void report_missing_editing_actions() {
  static bool reported = false;
  if (reported)
    return;
  reported = true;

  std::string with_default;
  std::string unavailable;
  for (const std::string_view name : optional_editing_actions) {
    if (has_editing_action<InputAction>(name))
      continue;
    std::string &list =
        has_default_text_chord(name) ? with_default : unavailable;
    if (!list.empty())
      list += ", ";
    list += name;
  }
  if (with_default.empty() && unavailable.empty())
    return;
  if (!with_default.empty())
    log_warn("text_input: {} has no enumerator for: {}. They have no host "
             "enumerator and will use library default chords where "
             "available. Add and bind the enumerator to customize them, or "
             "ignore this if the defaults are intended.",
             type_name<InputAction>(), with_default);
  if (!unavailable.empty())
    log_warn("text_input: {} has no enumerator for: {}. They have no host "
             "enumerator and no library default chord on this platform, so "
             "they are unavailable. Add and bind the enumerator to enable "
             "them, or ignore this if they are not needed.",
             type_name<InputAction>(), unavailable);
}

// Given a local x coordinate within a text field, find the byte offset
// in the display text that's closest to that position.
inline size_t pixel_x_to_byte_offset(const std::string &text, float local_x,
                                     Font font, float font_size) {
  size_t result = 0;
  float best_dist = std::abs(local_x);
  for (size_t i = 0; i < text.size();) {
    size_t next = ui::next_grapheme_end(text, i);
    std::string sub = text.substr(0, next);
    Vector2Type sz = measure_text(font, sub.c_str(), font_size, 1.f);
    float dist = std::abs(local_x - sz.x);
    if (dist < best_dist) {
      best_dist = dist;
      result = next;
    }
    i = next;
  }
  return result;
}

/// Creates a single-line text input field.
///
/// @param ctx The UI context
/// @param ep_pair Entity-parent pair for hierarchy
/// @param text Reference to the string that will be edited
/// @param config Component configuration
/// @param controller Pending set/focus/select requests, if any. The
///        TextInputController overload below is the spelling callers use.
///
/// Features:
/// - Click to focus, keyboard input when focused
/// - Backspace to delete, Enter to submit
/// - Left/Right arrows to move cursor
/// - Home/End to jump to start/end
/// - Visual cursor that blinks when focused
/// - Full UTF-8/CJK support
///
/// Usage:
/// ```cpp
/// std::string username;
/// if (text_input(ctx, mk(parent), username,
///                ComponentConfig{}.with_label("Username"))) {
///   // Text was changed
/// }
/// ```
ElementResult text_input(HasUIContext auto &ctx, EntityParent ep_pair,
                         std::string &text,
                         ComponentConfig config = ComponentConfig(),
                         TextInputController *controller = nullptr) {
  auto [entity, parent] = deref(ep_pair);
  using InputAction =
      typename std::remove_reference_t<decltype(ctx)>::value_type;

  // Consumed before anything reads the field, so a request made before the
  // field existed lands in its first build rather than the one after. A
  // pending replacement wins over the bound string and then goes through
  // the same external-replacement sync a host write does: one path decides
  // what happens to the caret, the selection and the undo history.
  TextInputController::Pending pending =
      controller ? controller->take_pending()
                 : TextInputController::Pending{};
  const bool replacement_changed =
      pending.text.has_value() && *pending.text != text;
  if (pending.text)
    text = *pending.text;

  // Initialize state
  auto &state = init_state<HasTextInputState>(
      entity,
      [&](HasTextInputState &s) {
        if (s.text() != text)
          replace_text_externally(s, text);
        s.changed_since = false;
      },
      text);

  auto &submit_state = entity.template addComponentIfMissing<IsSubmittable>();
  submit_state.submitted = false;

  // Apply readonly/disabled from config each frame
  state.readonly = config.text_readonly;
  state.disabled = config.disabled;
  state.masked = config.mask_char.has_value();
  state.copy_disabled = config.text_copy_disabled;
  state.cut_disabled = config.text_cut_disabled;
  state.paste_disabled = config.text_paste_disabled;
  state.escape_blurs = config.text_escape_blurs;

  if (replacement_changed)
    state.scroll_offset_x = 0.f;
  // Before the display text and caret are read below, so the selection
  // that paints this frame is the one that was asked for.
  if (pending.selection)
    detail::apply_selection_request(state, *pending.selection);

  // Disabled: skip focus entirely, render with reduced opacity
  if (state.disabled) {
    config.opacity = std::min(config.opacity, ctx.theme.disabled_opacity);
  }

  // Extract label before clearing config
  std::string label = config.label;
  config.label = "";
  bool has_label = !label.empty();

  // Apply default size
  if (config.size.is_default) {
    auto def =
        UIStylingDefaults::get().find_component_config(ComponentType::TextInput);
    config.size = def ? def->size
                      : ComponentSize(pixels(default_component_size.x * 1.5f),
                                      pixels(default_component_size.y));
  }

  const Padding requested_padding = config.padding;
  const bool caller_set_padding = requested_padding.top.dim != Dim::None ||
                                  requested_padding.left.dim != Dim::None ||
                                  requested_padding.bottom.dim != Dim::None ||
                                  requested_padding.right.dim != Dim::None;
  if (caller_set_padding)
    config.padding = Padding{};

  config.flex_direction = FlexDirection::Row;
  init_component(ctx, ep_pair, config, ComponentType::TextInput, false,
                 "text_input");

  auto base_corners = RoundedCorners(
      config.rounded_corners.value_or(ctx.theme.rounded_corners));
  auto field_size = has_label ? config.size.scale_x(0.5f) : config.size;

  // Only add rounded corners component if any corners are actually rounded
  // This respects intentional square corner designs
  if (base_corners.get().any()) {
    auto &corners_cmp =
        entity.template addComponentIfMissing<HasRoundedCorners>();
    corners_cmp.rounded_corners = base_corners.get();
    corners_cmp.roundness = config.roundness.value_or(ctx.theme.roundness);
    corners_cmp.radius_px = config.corner_radius.has_value()
                                ? config.corner_radius
                                : ctx.theme.corner_radius;
    corners_cmp.segments = config.segments.value_or(ctx.theme.segments);
    corners_cmp.corner_radii = config.corner_radii;
    corners_cmp.corner_curve =
        config.corner_curve.value_or(ctx.theme.corner_curve);
  }

  // Create label
  if (has_label) {
    div(ctx, mk(entity, 0),
        ComponentConfig::inherit_from(config, "text_input_label")
            .with_size(field_size)
            .with_label(label)
            .with_background(config.color_usage == Theme::Usage::Default
                ? Theme::Usage::None : config.color_usage)
            .with_rounded_corners(base_corners.right_sharp())
            .with_skip_tabbing(true)
            .with_render_layer(config.render_layer))
        .ent()
        .template addComponentIfMissing<InFocusCluster>();
  }

  // Build display text (apply mask if configured)
  std::string display_text = state.text();
  size_t display_cursor_pos = state.cursor_position;

  if (config.mask_char) {
    const size_t codepoint_count =
        codepoint_index_for_byte_offset(display_text, display_text.size());
    display_cursor_pos =
        codepoint_index_for_byte_offset(display_text, state.cursor_position);
    display_text = std::string(codepoint_count, *config.mask_char);
  }

  // Create input field container (clip overflow for horizontal scroll)
  auto field_config =
      ComponentConfig::inherit_from(config, "text_input_field")
          .with_size(field_size)
          .with_rounded_corners(has_label ? base_corners.left_sharp()
                                          : base_corners)
          .with_alignment(TextAlignment::Left)
          .with_overflow(Overflow::Hidden)
          .with_select_on_focus(false)
          .with_render_layer(config.render_layer + 1);
  // Only impose the theme fill when the caller did not pick one, or an app
  // with its own tokens cannot theme the field.
  const bool caller_set_background =
      config.color_usage == Theme::Usage::Custom &&
      config.custom_color.has_value();
  if (caller_set_background)
    field_config.with_custom_background(config.custom_color.value());
  else {
    field_config.with_background(Theme::Usage::Secondary);
    if (!field_config.has_border())
      field_config.with_border(ctx.theme.control_border(ctx.theme.secondary), 1.f);
  }

  auto field_result = div(ctx, mk(entity, has_label ? 1 : 0), field_config);

  auto &field_entity = field_result.ent();
  field_entity.template addComponentIfMissing<ConsumesDirectionalInput>();
  entity.template addComponentIfMissing<FocusProxy>().target = field_entity.id;

  // Ensure HasLabel exists and set display text
  auto &field_label = field_entity.template addComponentIfMissing<HasLabel>();
  // display_text stays the real (masked) text: the cursor and scroll maths read
  // it, so routing the hint through it would park the caret after the hint.
  const bool show_placeholder =
      display_text.empty() && !config.placeholder.empty();
  field_label.label = show_placeholder ? config.placeholder : display_text;
  // Entities persist across frames, so the muted colour has to be cleared
  // again rather than only set.
  if (show_placeholder)
    field_label.explicit_text_color =
        config.placeholder_color.value_or(ctx.theme.font_muted);
  else if (config.custom_text_color.has_value())
    field_label.explicit_text_color = config.custom_text_color;
  else
    field_label.explicit_text_color.reset();

  // The batched text renderer draws at label_rect.x directly, without
  // draw_text_in_rect's 5px internal margin. text_x_offset already
  // subtracts this value, so cursor/selection must use the same origin.
  constexpr float DRAW_TEXT_MARGIN = 5.f;

  // Derive font size and padding from field height so everything scales
  // proportionally. Uses previous frame's computed height (converges in 1 frame).
  {
    auto &field_cmp = field_entity.template get<UIComponent>();
    float field_h = field_cmp.computed[Axis::Y];
    if (field_h > 0.f) {
      std::string fn = config.font_name != UIComponent::UNSET_FONT
                           ? config.font_name
                           : UIComponent::DEFAULT_FONT;
      // Height-derived only as a fallback: an explicit size otherwise gets
      // silently replaced, and a tall field renders text that overflows it.
      const Size fs = config.font_size_explicitly_set
                          ? config.font_size
                          : pixels(field_h * 0.5f);
      field_cmp.enable_font(fn, fs, true);

      float pad_w;
      if (caller_set_padding) {
        field_cmp.set_desired_padding(requested_padding);
        pad_w = field_cmp.computed_padd[Axis::left];
      } else {
        float pad_h = field_h * 0.125f;
        pad_w = field_h * 0.35f;
        field_cmp.set_desired_padding(Padding{.top = pixels(pad_h),
                                              .bottom = pixels(pad_h),
                                              .left = pixels(pad_w),
                                              .right = pixels(pad_w)});
      }
      field_cmp.padding_is_default = true;

      // draw_text_in_rect adds DRAW_TEXT_MARGIN internally; subtract it so
      // the total inset from the field edge equals pad_w. Apply horizontal
      // scroll offset to shift text left when overflowing.
      field_label.text_x_offset =
          pad_w - DRAW_TEXT_MARGIN - state.scroll_offset_x;
    }
  }

  // After the field and its FocusProxy exist -- focusing the wrapper
  // before that would leave focus on an entity with no listener for Tab
  // to ask -- and before focus is read, painted or fed this frame's keys.
  if (pending.focus && !state.disabled) {
    ctx.set_focus(entity.id);
    reset_blink(state);
  }

  // Update focus state - check if this field OR the parent container has focus
  if (!state.disabled) {
    field_entity.template addComponentIfMissing<InFocusCluster>();
  }
  bool field_has_focus = ctx.has_focus(field_entity.id);
  bool parent_has_focus = ctx.has_focus(entity.id);
  state.is_focused = !state.disabled && (field_has_focus || parent_has_focus);

  // Select all text when gaining focus via tab (not mouse click).
  // Mouse clicks position the cursor via the click listener instead.
  if (state.is_focused && !state.was_focused) {
    bool mouse_caused_focus = ctx.focus_modality == FocusSource::Pointer;
    // A caller who asked for focus, a caret or a selection in this batch
    // has already said where the caret goes; Tab's select-everything must
    // not answer over them.
    const bool caller_placed_caret =
        pending.focus || pending.selection.has_value();
    if (!mouse_caused_focus && !caller_placed_caret &&
        state.text_size() > 0) {
      state.selection_anchor = 0;
      state.cursor_position = state.text_size();
      reset_blink(state);
    }
  }
  state.was_focused = state.is_focused;

  if (state.is_focused) {
    auto focus_color = ctx.theme.accent;
    field_entity.template addComponentIfMissing<HasBorder>();
    field_entity.template get<HasBorder>().border =
        Border::all(focus_color, pixels(2.0f));
  }

  // Render cursor as overlay when focused
  if (state.is_focused) {
    float blink_dt = ctx.dt > 0.f ? ctx.dt : (1.f / 60.f);
    bool show_cursor = update_blink(state, blink_dt);

    auto &field_cmp = field_entity.template get<UIComponent>();
    auto font_manager = EntityHelper::get_singleton_cmp<FontManager>();

    float cursor_x = 0.f;
    float screen_height = 720.f;
    float screen_width = 1280.f;
    if (auto *pcr = EntityHelper::get_singleton_cmp<
            window_manager::ProvidesCurrentResolution>()) {
      screen_height = static_cast<float>(pcr->current_resolution.height);
      screen_width = static_cast<float>(pcr->current_resolution.width);
    }

    const auto &theme = imm::ThemeDefaults::get().theme;
    // Pass the Size, not its raw .value re-tagged as pixels: an h720() font
    // size carries the 20/720 fraction, so that resolved to 0.028px.
    float actual_font_size = resolve_font_size(
        field_cmp.font_size, screen_height, field_cmp.resolved_scaling_mode,
        theme.ui_scale, theme.text_scale, screen_height, screen_width);

    float pad_left = field_cmp.computed_padd[Axis::left];
    float pad_top = field_cmp.computed_padd[Axis::top];

    float cursor_height = actual_font_size;
    float cursor_y = 0.f;

    if (font_manager) {
      std::string font_name = config.font_name == UIComponent::UNSET_FONT
                                  ? UIComponent::DEFAULT_FONT
                                  : config.font_name;
      Font font = font_manager->get_font(font_name);
      font_manager->set_active(font_name);

      RectangleType field_rect = field_cmp.rect();
      const std::string &measure_str =
          display_text.empty() ? std::string(" ") : display_text;

      Vector2Type margin_px{0.f, DRAW_TEXT_MARGIN};
      // Measuring to place the caret, not drawing -- and a field that has
      // scrolled its content is meant to overflow, so no overflow report.
      TextPositionResult text_pos = position_text_ex(
          *font_manager, measure_str.c_str(), field_rect,
          TextAlignment::Left, margin_px, actual_font_size,
          /*extra_spacing=*/0.f, TextOverflow::Clip,
          /*report_overflow=*/false);

      cursor_height = text_pos.rect.height;
      cursor_y = text_pos.rect.y - field_rect.y - pad_top;

      // text_x_offset places the DrawTextEx origin at (pad_w - DRAW_TEXT_MARGIN)
      // from rect().x. The cursor is positioned within the content area which
      // starts at pad_w from rect().x. Shift by -DRAW_TEXT_MARGIN so cursor
      // aligns with the DrawTextEx origin where measure_text values apply.
      float text_start_x = -DRAW_TEXT_MARGIN;

      if (!display_text.empty() && display_cursor_pos > 0) {
        size_t safe_pos = std::min(display_cursor_pos, display_text.size());
        std::string text_before = display_text.substr(0, safe_pos);
        Vector2Type text_size =
            measure_text(font, text_before.c_str(), actual_font_size, 1.f);
        cursor_x = text_start_x + text_size.x;
      } else {
        cursor_x = text_start_x;
      }

      // Horizontal scroll: keep cursor visible within the content area
      float content_w = field_rect.width - pad_left -
                        field_cmp.computed_padd[Axis::right];
      if (content_w > 0.f) {
        constexpr float SCROLL_MARGIN = 4.f;
        if (cursor_x - state.scroll_offset_x > content_w - SCROLL_MARGIN)
          state.scroll_offset_x = cursor_x - content_w + SCROLL_MARGIN;
        if (cursor_x - state.scroll_offset_x < SCROLL_MARGIN)
          state.scroll_offset_x = cursor_x - SCROLL_MARGIN;
        if (state.scroll_offset_x < 0.f)
          state.scroll_offset_x = 0.f;
      }

      cursor_x -= state.scroll_offset_x;

    }

    // Selection highlight
    if (state.has_selection() && font_manager) {
      std::string font_name = config.font_name == UIComponent::UNSET_FONT
                                   ? UIComponent::DEFAULT_FONT
                                   : config.font_name;
      Font font = font_manager->get_font(font_name);

      float sel_text_x = -DRAW_TEXT_MARGIN;

      auto measure_x = [&](size_t byte_pos) -> float {
        if (byte_pos == 0 || display_text.empty()) return sel_text_x;
        size_t safe = std::min(byte_pos, display_text.size());
        std::string sub = display_text.substr(0, safe);
        Vector2Type sz = measure_text(font, sub.c_str(), actual_font_size, 1.f);
        return sel_text_x + sz.x;
      };

      size_t sel_start_byte = state.selection_start();
      size_t sel_end_byte = state.selection_end();
      if (config.mask_char) {
        // For masked text, convert byte positions to codepoint positions
        sel_start_byte =
            codepoint_index_for_byte_offset(state.text(), sel_start_byte);
        sel_end_byte =
            codepoint_index_for_byte_offset(state.text(), sel_end_byte);
      }

      float sel_x1 = measure_x(sel_start_byte) - state.scroll_offset_x;
      float sel_x2 = measure_x(sel_end_byte) - state.scroll_offset_x;
      float sel_width = std::max(sel_x2 - sel_x1, 2.f);

      // Distinct translucent tint, NOT theme.accent (which can equal the text
      // color, e.g. amber-on-amber, making selected text unreadable).
      Color sel_color{70, 130, 220, 110};
      (void)div(
          ctx, mk(field_entity, 1),
          ComponentConfig()
              .with_size(ComponentSize(pixels(sel_width), pixels(cursor_height)))
              .with_custom_background(sel_color)
              .with_corner_radius(0)
              .with_absolute_position(sel_x1, cursor_y)
              .with_skip_tabbing(true)
              .with_skip_grid_snap()
              .with_debug_name("selection")
              .with_render_layer(config.render_layer + 5));
    }

    constexpr float CURSOR_WIDTH = 2.0f;

    (void)div(
        ctx, mk(field_entity, 0),
        ComponentConfig()
            .with_size(ComponentSize(pixels(CURSOR_WIDTH), pixels(cursor_height)))
            .with_custom_background(ctx.theme.font)
              .with_corner_radius(0)
            .with_absolute_position(cursor_x, cursor_y)
            .with_opacity(show_cursor ? 1.0f : 0.0f)
            .with_skip_tabbing(true)
            .with_skip_grid_snap()
            .with_debug_name("cursor")
            .with_render_layer(config.render_layer + 10));
  }

  // Click to focus, position cursor, handle multi-click and shift+click
  field_entity.template addComponentIfMissing<HasClickListener>(
      [&ctx](Entity &ent) {
        // The state is on the widget's outer entity, not on this field.
        HasTextInputState *sp = state_for_field<HasTextInputState>(ent);
        if (!sp) return;
        auto &s = *sp;
        if (s.disabled) return;
        ctx.set_focus(ent.id);
        auto &cmp = ent.get<UIComponent>();

        bool shift = input::is_key_down(keys::LEFT_SHIFT) ||
                     input::is_key_down(keys::RIGHT_SHIFT);

        auto *fm = EntityHelper::get_singleton_cmp<FontManager>();
        if (!fm) {
          if (!shift) s.clear_selection();
          reset_blink(s);
          return;
        }

        std::string fn = cmp.font_name == UIComponent::UNSET_FONT
                             ? UIComponent::DEFAULT_FONT
                             : cmp.font_name;
        Font font = fm->get_font(fn);

        float screen_h = 720.f;
        float screen_w = 1280.f;
        if (auto *pcr = EntityHelper::get_singleton_cmp<
                window_manager::ProvidesCurrentResolution>()) {
          screen_h = static_cast<float>(pcr->current_resolution.height);
          screen_w = static_cast<float>(pcr->current_resolution.width);
        }

        const auto &theme = imm::ThemeDefaults::get().theme;
        float afs = resolve_font_size(cmp.font_size, screen_h,
                                      cmp.resolved_scaling_mode,
                                      theme.ui_scale, theme.text_scale,
                                      screen_h, screen_w);

        RectangleType fr = cmp.rect();
        float pad_left = cmp.computed_padd[Axis::left];
        float local_x = ctx.mouse.pos.x - fr.x - pad_left +
                         DRAW_TEXT_MARGIN + s.scroll_offset_x;
        // HasLabel carries the masked spelling when there is one, which is
        // what click positioning wants -- but it also carries the PLACEHOLDER
        // when the field is empty, which it very much does not. Measuring the
        // hint put the caret at an offset inside it, and the first keystroke
        // then inserted past the end of an empty string: std::string::insert
        // throws rather than clamping, so clicking a placeholder field and
        // typing aborted the process.
        //
        // An empty field has exactly one caret position, so answer 0 directly
        // rather than measuring anything.
        const std::string dt =
            s.text().empty()
                ? std::string()
                : (ent.has<HasLabel>() ? ent.get<HasLabel>().label : s.text());
        const size_t display_pos =
            pixel_x_to_byte_offset(dt, local_x, font, afs);
        const size_t click_pos =
            s.masked ? byte_offset_for_codepoint(s.text(), display_pos)
                     : display_pos;

        // Multi-click detection (double = word, triple = select all)
        float now = static_cast<float>(graphics::get_time());
        if (s.last_click_time >= 0.f &&
            (now - s.last_click_time) < text_selection::kMultiClickTime &&
            (click_pos > s.last_click_pos
                 ? click_pos - s.last_click_pos
                 : s.last_click_pos - click_pos) <=
                text_selection::kMultiClickDist) {
          s.click_count++;
        } else {
          s.click_count = 1;
        }
        s.last_click_time = now;
        s.last_click_pos = click_pos;

        if (s.click_count >= 3) {
          // Triple click: select all
          s.selection_anchor = 0;
          s.cursor_position = s.text_size();
          s.click_count = 0;
        } else if (s.click_count == 2) {
          // Double click: select word
          auto [ws, we] = select_word_at(s.text(), click_pos);
          s.selection_anchor = ws;
          s.cursor_position = we;
        } else {
          // Single click: position cursor
          if (shift) {
            if (!s.selection_anchor)
              s.selection_anchor = s.cursor_position;
          } else {
            s.clear_selection();
          }
          s.cursor_position = click_pos;
        }
        reset_blink(s);
      });

  // Handle input when focused
  if (state.is_focused) {
    report_missing_editing_actions<InputAction>();
    bool editable = !state.readonly;

    // Undo/Redo (before clipboard/char input so Ctrl+Z doesn't insert)
    if (editable) {
      if (text_action_pressed<InputAction>(ctx, "TextUndo")) {
        state.undo();
        reset_blink(state);
      }
      if (text_action_pressed<InputAction>(ctx, "TextRedo")) {
        state.redo();
        reset_blink(state);
      }
    }

    // Copy is allowed while readonly unless the field disables it.
    // Cut/Paste need editable and honour their own disable flags.
    {
      if (!state.copy_disabled &&
          text_action_pressed<InputAction>(ctx, "TextCopy")) {
        if (state.has_selection())
          clipboard::set_text(state.selected_text());
      }
    }
    if (editable) {
      {
        if (!state.cut_disabled &&
            text_action_pressed<InputAction>(ctx, "TextCut")) {
          if (state.has_selection()) {
            state.push_undo_snapshot();
            clipboard::set_text(state.selected_text());
            delete_selection(state);
            reset_blink(state);
          }
        }
      }
      {
        if (!state.paste_disabled &&
            text_action_pressed<InputAction>(ctx, "TextPaste")) {
          state.push_undo_snapshot();
          if (state.has_selection()) delete_selection(state);
          std::string clip = clipboard::get_text();
          if (!clip.empty()) {
            insert_pasted_text(state, clip);
            state.clear_selection();
            reset_blink(state);
          }
        }
      }
    }

    // Select all (allowed in readonly)
    if (text_action_pressed<InputAction>(ctx, "TextSelectAll")) {
      state.selection_anchor = 0;
      state.cursor_position = state.text_size();
      reset_blink(state);
    }

    // Character input (replaces selection) - only if editable
    if (editable) {
      for (int key = input::get_char_pressed(); key > 0;
           key = input::get_char_pressed()) {
        state.push_undo_snapshot();
        if (state.has_selection()) delete_selection(state);
        if (insert_char(state, key)) {
          state.clear_selection();
          reset_blink(state);
        }
      }
    } else {
      // Drain the char queue so keys don't accumulate
      while (input::get_char_pressed() > 0) {}
    }

    // Shift-as-modifier: check raw shift state to extend/start selection
    // during any movement. This replaces separate Select* actions.
    bool shift_held = input::is_key_down(keys::LEFT_SHIFT) ||
                      input::is_key_down(keys::RIGHT_SHIFT);

    auto navigate = [&](auto move_fn) {
      if (shift_held) {
        if (!state.selection_anchor)
          state.selection_anchor = state.cursor_position;
      }
      move_fn();
      if (!shift_held) {
        state.clear_selection();
      }
      reset_blink(state);
    };

    // Word-level movement (Ctrl+Arrow / Alt+Arrow)
    {
      if (text_action_pressed<InputAction>(ctx, "TextWordLeft", true)) {
        navigate([&] {
          if (!shift_held && state.has_selection()) {
            state.cursor_position = state.selection_start();
          } else {
            move_cursor_word_left(state);
          }
        });
      }
    }
    {
      if (text_action_pressed<InputAction>(ctx, "TextWordRight", true)) {
        navigate([&] {
          if (!shift_held && state.has_selection()) {
            state.cursor_position = state.selection_end();
          } else {
            move_cursor_word_right(state);
          }
        });
      }
    }

    // Character-level selection movement (Shift+Arrow via chord actions).
    // These are kept for backward compatibility; the shift_held path in
    // navigate() handles selection automatically.
    {
      if (text_action_pressed<InputAction>(ctx, "TextSelectLeft", true)) {
        navigate([&] { move_cursor_left(state); });
      }
    }
    {
      if (text_action_pressed<InputAction>(ctx, "TextSelectRight", true)) {
        navigate([&] { move_cursor_right(state); });
      }
    }

    // Plain left/right movement (collapses selection when shift not held).
    if (ctx.pressed_or_repeat(InputAction::WidgetLeft)) {
      navigate([&] {
        if (!shift_held && state.has_selection()) {
          state.cursor_position = state.selection_start();
        } else {
          move_cursor_left(state);
        }
      });
    }
    if (ctx.pressed_or_repeat(InputAction::WidgetRight)) {
      navigate([&] {
        if (!shift_held && state.has_selection()) {
          state.cursor_position = state.selection_end();
        } else {
          move_cursor_right(state);
        }
      });
    }

    // Deletion (word-level and character-level) - only if editable
    if (editable) {
      {
        if (text_action_pressed<InputAction>(ctx, "TextDeleteWordBack", true)) {
          state.push_undo_snapshot();
          if (state.has_selection()) {
            delete_selection(state);
          } else {
            delete_word_before_cursor(state);
          }
          reset_blink(state);
        }
      }
      {
        if (text_action_pressed<InputAction>(ctx, "TextDeleteWordForward", true)) {
          state.push_undo_snapshot();
          if (state.has_selection()) {
            delete_selection(state);
          } else {
            delete_word_after_cursor(state);
          }
          reset_blink(state);
        }
      }
      {
        if (text_action_pressed<InputAction>(ctx, "TextDeleteLineBack", true)) {
          state.push_undo_snapshot();
          if (state.has_selection()) {
            delete_selection(state);
          } else {
            delete_to_line_start(state);
          }
          reset_blink(state);
        }
      }
      {
        if (text_action_pressed<InputAction>(ctx, "TextDeleteLineForward", true)) {
          state.push_undo_snapshot();
          if (state.has_selection()) {
            delete_selection(state);
          } else {
            delete_to_line_end(state);
          }
          reset_blink(state);
        }
      }

      if (text_action_pressed<InputAction>(ctx, "TextBackspace", true)) {
        state.push_undo_snapshot();
        if (state.has_selection()) {
          delete_selection(state);
        } else {
          delete_before_cursor(state);
        }
        reset_blink(state);
      }
      if (text_action_pressed<InputAction>(ctx, "TextDelete", true)) {
        state.push_undo_snapshot();
        if (state.has_selection()) {
          delete_selection(state);
        } else {
          delete_at_cursor(state);
        }
        reset_blink(state);
      }
    }

    // Home/End: Shift extends selection, plain collapses it
    if (text_action_pressed<InputAction>(ctx, "TextHome", true)) {
      navigate([&] { state.cursor_position = 0; });
    }
    if (text_action_pressed<InputAction>(ctx, "TextEnd", true)) {
      navigate([&] { state.cursor_position = state.text_size(); });
    }

    // FAKE prevents try_to_grab from immediately re-focusing the first widget.
    // with_escape_blurs(false) leaves both focus and the press to the app.
    if (config.text_escape_blurs && ctx.pressed(InputAction::MenuBack)) {
      state.clear_selection();
      ctx.set_focus(ctx.FAKE);
    }

    // Enter/Submit
    if (ctx.pressed(InputAction::WidgetPress)) {
      submit_state.submitted = true;
      if (entity.has<HasTextInputListener>())
        if (auto &listener = entity.get<HasTextInputListener>();
            listener.on_submit)
          listener.on_submit(entity);
      if (config.on_submit) {
        const std::string submitted_text = state.text();
        config.on_submit(submitted_text);
      }
    }
  }

  text = state.text();
  // init_component saw a config whose label had already been taken out,
  // so it stamped a text field with no name and no value. The value is
  // what's on screen rather than what's in the field: a masked field
  // says its bullets, and an empty one doesn't pass its placeholder off
  // as text somebody typed.
  std::string accessible_value = state.text();
  if (config.mask_char)
    accessible_value = std::string(
        codepoint_index_for_byte_offset(accessible_value,
                                        accessible_value.size()),
        *config.mask_char);
  imm::detail::apply_accessibility(entity, config,
                                   AccessibleRole::TextInput, label,
                                   accessible_value);
  entity.template addComponentIfMissing<FocusClusterRoot>();
  ElementResult result{state.changed_since, entity};
  return result;
}

/// The same field, with a caller-owned controller for set / focus / select
/// requests. See TextInputController: requests may be made before the field
/// first builds, and each one runs once.
ElementResult text_input(HasUIContext auto &ctx, EntityParent ep_pair,
                         std::string &text, TextInputController &controller,
                         ComponentConfig config = ComponentConfig()) {
  return text_input(ctx, ep_pair, text, config, &controller);
}

} // namespace text_input

// Backward compatibility - expose in ui::imm namespace
namespace ui {
namespace imm {
using afterhours::text_input::text_input;
using afterhours::text_input::TextInputController;
} // namespace imm
} // namespace ui

} // namespace afterhours
