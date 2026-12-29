#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cmath>
#include <fstream>
#include <limits>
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

#include "imm_primitives.h"
#include "imm_layout.h"
#include "imm_controls.h"

namespace afterhours {

namespace ui {

namespace imm {

namespace detail {

// NaN/inf become 0; finite values clamp to [0,1] (clamp passes NaN).
static float sanitize_fraction(float v) {
  return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.f;
}

// Helper function to generate label text based on position and value
static std::string
generate_label_text(const std::string &original_label, float value,
                    SliderHandleValueLabelPosition position) {
  switch (position) {
  case SliderHandleValueLabelPosition::None:
  case SliderHandleValueLabelPosition::OnHandle:
    return original_label;
  case SliderHandleValueLabelPosition::WithLabel:
    return original_label + ": " +
           std::to_string(std::lround(value * 100)) + "%";
  case SliderHandleValueLabelPosition::WithLabelNewLine:
    return original_label + "\n" +
           std::to_string(std::lround(value * 100)) + "%";
  }
  return original_label;
}

// Helper function to update label entity
static void update_label_entity(Entity &entity, const std::string &new_text) {
  if (entity.has<ui::HasLabel>()) {
    entity.get<ui::HasLabel>().set_label(new_text);
  }
}

// Screen pixels, because every caller compares it with a laid-out rect or a
// pointer. The mode matters for the same reason: an Adaptive knob on screen
// is bigger than its logical number, and travel measured from the logical
// one would put the handle somewhere the cursor is not.
static float slider_size_px(const Size &sz, float track_w, float screen_w,
                            float screen_h, ScalingMode mode, float ui_scale) {
  if (sz.dim == Dim::Percent)
    return sz.value * track_w;
  return resolve_to_pixels(sz, screen_w, mode, ui_scale, screen_h, screen_w);
}

} // namespace detail


// The parts of a composite take a theme usage by default, but setting one
// clobbers a colour the caller inherited down: with_color_usage leaves
// custom_color populated and unread. Only fill in the default.
inline void default_color_usage(ComponentConfig &cfg, Theme::Usage usage) {
  if (!cfg.custom_color.has_value())
    cfg.with_color_usage(usage);
}

ElementResult slider(HasUIContext auto &ctx, EntityParent ep_pair,
                     float &owned_value,
                     ComponentConfig config = ComponentConfig(),
                     SliderHandleValueLabelPosition handle_label_position =
                         SliderHandleValueLabelPosition::None) {
  auto [entity, parent] = deref(ep_pair);

  std::string original_label = config.label;
  config.label = "";

  // Compact mode: skip label area when no label provided
  bool compact = original_label.empty();

  auto original_color_usage = config.color_usage;
  config.with_color_usage(Theme::Usage::None);
  // Use Row layout so label and background sit side-by-side, not stacked
  config.with_flex_direction(FlexDirection::Row);
  if (config.slider_fixed_thumb.has_value() &&
      config.min_height.dim == Dim::None)
    config.with_min_height(pixels(MIN_TOUCH_TARGET));
  init_component(ctx, ep_pair, config, ComponentType::Slider, true, "slider");
  config.color_usage = original_color_usage;

  // Create main label (only when label is provided)
  if (!compact) {
    std::string main_label_text = detail::generate_label_text(
        original_label, detail::sanitize_fraction(owned_value),
        handle_label_position);
    auto label_corners = RoundedCorners(config.rounded_corners.value())
                             .sharp(TOP_RIGHT)
                             .sharp(BOTTOM_RIGHT);

    auto label_config = ComponentConfig::inherit_from(config, "slider_text")
                            .with_size(config.size)
                            .with_label(main_label_text)
                            .with_rounded_corners(label_corners)
                            .with_render_layer(config.render_layer + 0);
    if (original_color_usage == Theme::Usage::Default && !label_config.custom_color)
      label_config.with_color_usage(Theme::Usage::None);
    auto label = div(ctx, mk(entity, entity.id + 0), label_config);
    label.ent()
        .template get<UIComponent>()
        .set_desired_width(percent(0.5f))
        .set_desired_height(percent(1.f));
    label.ent().template addComponentIfMissing<InFocusCluster>();
  }

  // Create slider background
  // In compact mode, use full rounded corners; otherwise sharp on left
  auto elem_corners =
      compact ? RoundedCorners(config.rounded_corners.value())
              : RoundedCorners(config.rounded_corners.value()).left_sharp();
  ComponentSize bg_size{percent(compact ? 1.f : .5f), percent(1.f)};

  auto bg_config = ComponentConfig::inherit_from(config, "slider_background")
                       .with_size(bg_size)
                       .with_rounded_corners(elem_corners)
                       .with_render_layer(config.render_layer + 1);
  default_color_usage(bg_config, Theme::Usage::Secondary);
  if (config.slider_style.has_value() || config.slider_fixed_thumb.has_value()) {
    bg_config.with_color_usage(Theme::Usage::None)
        .with_justify_content(JustifyContent::Center);
  }
  auto elem = div(ctx, mk(entity, parent.id + entity.id + 0), bg_config);

  elem.ent().template get<UIComponent>().set_desired_width(bg_size.x_axis);

  Entity &slider_bg = elem.ent();
  slider_bg.template addComponentIfMissing<InFocusCluster>();

  // A fixed thumb rides the styled path, which already maps the value over
  // the track minus the knob and draws a track and fill under it. That path
  // is why the knob-compression residue was only ever the default handle: a
  // quarter of the track, whatever the track happens to measure.
  const bool styled =
      config.slider_style.has_value() || config.slider_fixed_thumb.has_value();
  SliderStyle slider_style = config.slider_style.value_or(SliderStyle{});
  if (config.slider_fixed_thumb.has_value()) {
    slider_style.handle_size = *config.slider_fixed_thumb;
    if (!config.slider_style.has_value()) {
      Size thickness = h720(8.0f);
      thickness.screen_reference = ScreenReference::Height;
      slider_style.track_thickness = thickness;
    }
  }
  const Size knob_size = slider_style.handle_size;
  const Size track_thickness_sz = slider_style.track_thickness;
  if (styled)
    slider_bg.removeComponentIfExists<HasColor>();

  if (slider_bg.is_missing<ui::HasSliderState>())
    slider_bg.addComponent<ui::HasSliderState>(owned_value);

  HasSliderState &sliderState = slider_bg.get<ui::HasSliderState>();
  if (!sliderState.changed_since)
    sliderState.value = detail::sanitize_fraction(owned_value);

  // Painted parts rebuild next frame; labels update in place.
  const ScalingMode slider_scaling =
      slider_bg.get<UIComponent>().resolved_scaling_mode;
  auto apply_slider_value = [&sliderState, handle_label_position](
                                Entity &target, float new_value_pct) {
    if (!std::isfinite(new_value_pct))
      return; // degenerate maths (e.g. 0-width track) keeps the old value
    float clamped = std::clamp(new_value_pct, 0.f, 1.f);
    if (clamped == sliderState.value)
      return;
    sliderState.value = clamped;
    sliderState.changed_since = true;
    if (handle_label_position != SliderHandleValueLabelPosition::OnHandle)
      return;
    for (EntityID child_id : target.get<UIComponent>().children) {
      Entity &child = UICollectionHolder::getEntityForIDEnforce(child_id);
      if (child.has<ui::HasLabel>()) {
        detail::update_label_entity(
            child, std::to_string(std::lround(sliderState.value * 100)));
        break;
      }
    }
  };

  // The listener is restated every build rather than installed once: it
  // captures the knob size, styling and scaling mode, so a slider that gains
  // a fixed thumb (or a style) won't keep dragging by the old arithmetic.
  slider_bg.addComponentIfMissing<ui::HasDragListener>([](Entity &) {}).cb =
      [apply_slider_value, &sliderState, &ctx, styled, knob_size, slider_scaling](Entity &draggable) {
        UIComponent &cmp = draggable.get<UIComponent>();
        // A scaled track is drawn in layout space, so the pointer comes
        // back there and the track keeps its layout rect. Rotation alone
        // keeps the older rect-plus-unrotate path below.
        const auto matrix =
            ::afterhours::ui::detail::resolve_matrix_transform(draggable);
        Rectangle rect = cmp.rect();
        if (!matrix && draggable.has<HasUIModifiers>())
          rect = draggable.get<HasUIModifiers>().apply_modifier(rect);
        const auto world =
            ::afterhours::ui::detail::resolve_world_transform(draggable, rect);
        if (!matrix)
          rect = world.rect;
        const float handle_w =
            styled ? detail::slider_size_px(knob_size, rect.width,
                                            ctx.screen_width, ctx.screen_height,
                                            slider_scaling, ctx.theme.ui_scale)
                   : rect.width * 0.25f;
        const float travel = rect.width - handle_w;
        if (travel <= 0.f)
          return;
        // The track is drawn in world space, so bring the pointer back into
        // the track's unrotated frame before mapping it onto travel.
        const Vector2Type pointer =
            ::afterhours::ui::detail::pointer_in_entity_space(
                draggable, {ctx.mouse.pos.x, ctx.mouse.pos.y});
        Vector2Type mouse = ::afterhours::ui::detail::rotate_point_around(
            pointer, world.rot_center, -world.rotation);
        if (matrix) {
          const auto inv = matrix->inverse();
          if (!inv)
            return;
          const auto local = inv->try_map(pointer);
          if (!local)
            return;
          mouse = *local;
        }
        const float mouse_x = mouse.x;
        if (ctx.mouse.just_pressed) {
          // On-handle grabs keep the grab point; track clicks centre it.
          const float handle_left = rect.x + sliderState.value * travel;
          const bool on_handle = mouse_x >= handle_left &&
                                 mouse_x <= handle_left + handle_w;
          sliderState.grab_offset =
              on_handle ? mouse_x - handle_left : handle_w * 0.5f;
        }
        apply_slider_value(draggable,
                           (mouse_x - rect.x - sliderState.grab_offset) /
                               travel);
      };

  // Create handle - use bg_size (not original config) so handle stays within track
  const auto dim = config.size.x_axis.dim;
  const float track_val = config.size.x_axis.value * (compact ? 1.f : .5f);

  // Warn about tiny widths
  const bool tiny_width =
      (is_exact_size(dim) && track_val < 8.0f) ||
      ((dim == Dim::Percent || dim == Dim::ScreenPercent) && track_val < 0.02f);
  if (tiny_width) {
    log_warn("slider width is very small (dim={}, value={:.4f}); slider handle "
             "may be invisible (component: {})",
             (int)dim, track_val, config.debug_name.c_str());
  }

  const Size handle_width_size = percent(0.25f);
  const Size handle_left_size = percent(sliderState.value * 0.75f);

  const Rectangle prev_rect = slider_bg.get<UIComponent>().rect();
  const float knob_px = detail::slider_size_px(
      knob_size, prev_rect.width, ctx.screen_width, ctx.screen_height,
      slider_scaling, ctx.theme.ui_scale);
  const float knob_frac =
      prev_rect.width > 0.f
          ? knob_px / prev_rect.width
          : (knob_size.dim == Dim::Percent ? knob_size.value : 0.f);
  const float knob_left_frac = sliderState.value * (1.f - knob_frac);

  auto handle_config =
      styled ? ComponentConfig::inherit_from(config, "slider_handle")
                   .with_size(ComponentSize{knob_size, knob_size})
                   .with_absolute_position()
                   .with_margin(Margin{.top = pixels(prev_rect.height > 0.f
                                                         ? (prev_rect.height - knob_px) * 0.5f
                                                         : 0.f),
                                       .left = percent(knob_left_frac)})
                   .with_rounded_corners(
                       config.rounded_corners.has_value() &&
                               config.rounded_corners.value().any()
                           ? std::bitset<4>(0b1111)
                           : config.rounded_corners.value())
                   .with_debug_name("slider_handle")
                   .with_render_layer(config.render_layer + 3)
             : ComponentConfig::inherit_from(config, "slider_handle")
                   .with_size(ComponentSize{handle_width_size, percent(1.f)})
                   .with_absolute_position()
                   .with_margin(Margin{.left = handle_left_size})
                   .with_rounded_corners(config.rounded_corners.value())
                   .with_debug_name("slider_handle")
                   .with_render_layer(config.render_layer + 2);
  default_color_usage(handle_config, Theme::Usage::Primary);
  if (styled && slider_style.handle.has_value())
    handle_config.with_custom_background(slider_style.handle.value());

  // The knob, and a styled slider's track and fill, are painted by the
  // background entity. It keeps the listeners, the state and the focus, so
  // hit-testing never knew about the children in the first place: the drag
  // handler maps the pointer over the track's own rect.
  auto &parts = slider_bg.template addComponentIfMissing<HasWidgetParts>();
  parts.reset(HasWidgetParts::Kind::Slider);
  parts.value = sliderState.value;
  parts.styled = styled;
  parts.knob_size = knob_size;
  parts.track_thickness = track_thickness_sz;
  parts.handle = detail::widget_part_style(ctx, handle_config);
  parts.handle_name = "slider_handle";
  parts.track_name = "slider_track";
  parts.fill_name = "slider_fill";

  if (config.widget_motion && parts.handle.color.a > 0) {
    // Only the colour is animated. The handle's position still comes
    // straight from the value the drag just set, because a slider whose
    // knob trails the pointer feels broken however nice the spring is.
    const bool grabbed = ctx.was_active(slider_bg.id) ||
                         slider_bg.get<ui::HasDragListener>().down;
    const Color rest = parts.handle.color;
    parts.handle.color = detail::aim_widget_colour(
        detail::widget_track<ColorType>(slider_bg,
                                        detail::WidgetTrack::SliderGrabColour),
        grabbed ? colors::hover_variant(rest) : rest,
        motion::ease(0.12f, motion::ease_out_strong()));
  }

  if (styled) {
    auto track_config =
        ComponentConfig::inherit_from(config, "slider_track")
            .with_rounded_corners(elem_corners)
            .with_debug_name("slider_track");
    default_color_usage(track_config, Theme::Usage::Secondary);
    if (slider_style.track.has_value())
      track_config.with_custom_background(slider_style.track.value());
    parts.track = detail::widget_part_style(ctx, track_config);

    auto fill_corners = RoundedCorners(elem_corners);
    if (sliderState.value < 0.99f)
      fill_corners.sharp(TOP_RIGHT).sharp(BOTTOM_RIGHT);
    auto fill_config =
        ComponentConfig::inherit_from(config, "slider_fill")
            .with_rounded_corners(fill_corners)
            .with_debug_name("slider_fill");
    default_color_usage(fill_config, Theme::Usage::Primary);
    if (slider_style.fill.has_value())
      fill_config.with_custom_background(slider_style.fill.value());
    parts.fill = detail::widget_part_style(ctx, fill_config);
    parts.has_fill = true;
  }

  // The on-handle value keeps an entity. It's sized by its text, and a
  // painted string would lose truncation, pseudo-locales and the e2e
  // visible-text registry to save one entity on an opt-in label. It's
  // positioned where the knob is, with the margin the knob used to take.
  if (handle_label_position == SliderHandleValueLabelPosition::OnHandle) {
    std::string handle_label_text =
        std::to_string(std::lround(sliderState.value * 100));
    auto handle_label_config =
        ComponentConfig::inherit_from(config, "slider_handle_label")
            .with_label(handle_label_text)
            .with_size(ComponentSize{children(), children()})
            .with_color_usage(Theme::Usage::Primary)
            .with_render_layer(config.render_layer + 3)
            .with_font(config.font_name, config.font_size)
            .with_absolute_position()
            .with_margin(handle_config.margin);

    auto handle_label = div(ctx, mk(slider_bg, 0), handle_label_config);
    handle_label.ent().template addComponentIfMissing<InFocusCluster>();
  }

  // Keyboard. The arrows go through the listener, which the input system
  // paces by time for a held key; Page, Home and End have no listener
  // twin, so the slider reads them during the build while it holds focus,
  // the way the colour editor's square reads up and down.
  const auto sane = [](float v, float fallback) {
    return std::isfinite(v) && v > 0.f ? std::min(v, 1.f) : fallback;
  };
  const SliderKeys keys_cfg = config.slider_keys.value_or(SliderKeys{});
  const float key_step = sane(keys_cfg.step, 0.01f);
  const float key_page = sane(keys_cfg.page, 0.10f);
  const bool opted_in = config.slider_keys.has_value();
  const bool full_keys = opted_in && !config.disabled;
  // Reassigned every frame rather than installed once: a listener that
  // captured the first frame's config would keep the old step after the
  // caller changed it, and keep the full keyboard after they took it away.
  const auto step_value =
      [apply_slider_value, &sliderState, opted_in, full_keys, key_step,
       disabled = config.disabled](Entity &ent, int dir) {
    if (disabled && opted_in)
      return;
    const bool shift = full_keys && (input::is_key_down(keys::LEFT_SHIFT) ||
                                     input::is_key_down(keys::RIGHT_SHIFT));
    const float step = (full_keys ? key_step : 0.01f) * (shift ? 10.f : 1.f);
    apply_slider_value(ent, sliderState.value + (dir < 0 ? -step : step));
  };
  slider_bg.addComponentIfMissing<ui::HasLeftRightListener>(
                [](Entity &, int) {})
      .cb = step_value;
  slider_bg.addComponentIfMissing<ui::HasValueListener>([](Entity &, int) {})
      .cb = step_value;
  sliderState.full_keyboard = full_keys;
  if (full_keys && ctx.has_focus(slider_bg.id) &&
      ctx.is_input_allowed(slider_bg.id)) {
    const auto pressed = [](int key) {
      return input::is_key_pressed(key) || input::is_key_pressed_repeat(key);
    };
    // Home and End are the ends of the track, which for a fraction slider
    // are its minimum and maximum by construction.
    if (pressed(keys::HOME))
      apply_slider_value(slider_bg, 0.f);
    else if (pressed(keys::END))
      apply_slider_value(slider_bg, 1.f);
    else if (pressed(keys::PAGE_UP))
      apply_slider_value(slider_bg, sliderState.value + key_page);
    else if (pressed(keys::PAGE_DOWN))
      apply_slider_value(slider_bg, sliderState.value - key_page);
  }

  owned_value = sliderState.value;
  detail::apply_accessibility(
      entity, config, AccessibleRole::Slider, original_label,
      fmt::format("{}%", std::lround(sliderState.value * 100)));
  entity.template addComponentIfMissing<FocusClusterRoot>();
  // Consumed on read, not cleared at the top of the build: the drag system runs
  // after it, so clearing first threw away the change it had just recorded and
  // any caller reading the returned bool never saw the drag at all.
  const bool changed = sliderState.changed_since;
  sliderState.changed_since = false;
  return ElementResult{changed, entity, sliderState.value};
}


template <typename Container>
ElementResult pagination(HasUIContext auto &ctx, EntityParent ep_pair,
                         const Container &options, size_t &option_index,
                         ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  if (options.empty())
    return {false, entity};

  if (entity.is_missing<ui::HasDropdownState>())
    entity.addComponent<ui::HasDropdownState>(
        options, nullptr, [&](size_t opt) {
          HasDropdownState &ds = entity.get<ui::HasDropdownState>();
          if (!ds.on) {
            ds.last_option_clicked = opt;
          }
        });
  HasDropdownState &dropdownState = entity.get<ui::HasDropdownState>();
  dropdownState.last_option_clicked = (size_t)option_index;
  dropdownState.changed_since = false;

  const auto on_option_click = [options, &ctx](Entity &dd, size_t i) {
    size_t index = i % options.size();
    HasDropdownState &ds = dd.get<ui::HasDropdownState>();
    ds.last_option_clicked = index;
    ds.on = !ds.on;
    ds.changed_since = true;

    EntityID id = dd.get<UIComponent>().children[index + 1];
    ctx.set_focus(id);
  };

  // Use styling defaults for size if none provided
  config.flex_direction = FlexDirection::Row;

  std::string label_str = config.label;
  config.label = "";

  bool first_time = init_component(
      ctx, ep_pair, config, ComponentType::Pagination, false, "pagination");

  int child_index = 0;

  if (button(
          ctx, mk(entity),
          ComponentConfig::inherit_from(config, "left")
              .with_size(ComponentSize{pixels(default_component_size.x / 4.f),
                                       config.size.y_axis})
              .with_label("<")
              .with_font(UIComponent::SYMBOL_FONT, 16.f)
              .with_no_wrap()
              .with_render_layer(config.render_layer))) {
    on_option_click(entity, detail::prev_index(option_index, options.size()));
  }

  for (size_t i = 0; i < options.size(); i++) {
    if (button(ctx, mk(entity, child_index + i),
               ComponentConfig::inherit_from(config,
                                             fmt::format("option {}", i + 1))
                   // Share whatever the arrows leave. A fixed 150px per option
                   // meant five pages needed 850px whatever the container was.
                   .with_size(ComponentSize{expand(), config.size.y_axis})
                   .with_label(std::string(options[i]))
                   .with_no_wrap()
                   .with_padding(Spacing::md)
                   .with_render_layer(config.render_layer + 1))) {
      on_option_click(entity, i);
    }
  }

  if (button(
          ctx, mk(entity),
          ComponentConfig::inherit_from(config, "right")
              .with_size(ComponentSize{pixels(default_component_size.x / 4.f),
                                       config.size.y_axis})
              .with_label(">")
              .with_font(UIComponent::SYMBOL_FONT, 16.f)
              .with_no_wrap()
              .with_render_layer(config.render_layer))) {
    on_option_click(entity, detail::next_index(option_index, options.size()));
  }

  if (first_time) {
    EntityID id = entity.get<UIComponent>()
                      .children[dropdownState.last_option_clicked + 1];
    ctx.set_focus(id);
  }

  option_index = dropdownState.last_option_clicked;
  return ElementResult{dropdownState.changed_since, entity,
                       dropdownState.last_option_clicked};
}



// ---------------------------------------------------------------------------
// Value motion, shared by the two progress widgets
// ---------------------------------------------------------------------------

// The track a progress widget owns. It is deliberately not in HasTracks:
// AdvanceTracks would advance it as well as the build pass, and the bar
// would run at twice the speed in an app that includes ui_motion.
struct HasValueMotionState : BaseComponent {
  motion::AnimatedValue<float> displayed;
  float phase = 0.f; // indeterminate sweep, 0..1
  bool primed = false;
};

namespace detail {
// Motion time, not wall time: pause, time_scale and the hitch ceiling all
// apply, exactly as they do to AdvanceTracks.
inline float widget_dt(float dt) {
  return std::isfinite(dt) ? motion::scaled_dt(std::max(dt, 0.f)) : 0.f;
}

// A changed value is a new goal, never a jump. The first sighting snaps --
// a bar that opens at 80% and fills from nothing is lying about the work.
// Reduced and instant motion land on the goal in the track itself, so there
// is no second rule here to disagree with that one.
inline HasValueMotionState &advance_value_motion(Entity &entity,
                                                 const ValueMotion &m,
                                                 float goal, float dt) {
  auto &st = entity.template addComponentIfMissing<HasValueMotionState>();
  const float step = widget_dt(dt);
  if (!st.primed) {
    st.primed = true;
    st.displayed.snap(goal);
  }
  st.displayed.set(goal, motion::ease(std::max(m.seconds, 0.f),
                                      motion::ease_out_strong()));
  st.displayed.advance(step);
  // A spinner is the information, so the sweep runs under reduced motion
  // the way essential tracks do. Pause still freezes it, through widget_dt.
  const float period =
      std::isfinite(m.period) && m.period > 0.f ? m.period : 1.f;
  st.phase = std::fmod(st.phase + step / period, 1.f);
  return st;
}
} // namespace detail

// Progress bar display options
enum class ProgressBarLabelStyle {
  None,       // No label
  Percentage, // Show "75%"
  Fraction,   // Show "75/100"
  Custom      // Use config.label as-is
};

// Progress bar - displays a value from 0.0 to 1.0 (or custom range)
// Unlike slider, this is read-only (no interaction)
ElementResult progress_bar(
    HasUIContext auto &ctx, EntityParent ep_pair, float value,
    ComponentConfig config = ComponentConfig(),
    ProgressBarLabelStyle label_style = ProgressBarLabelStyle::Percentage,
    float min_value = 0.f, float max_value = 1.f) {
  auto [entity, parent] = deref(ep_pair);

  std::string original_label = config.label;
  config.label = "";

  // Initialize as a non-interactive div
  init_component(ctx, ep_pair, config, ComponentType::Div, false,
                 "progress_bar");

  // Non-finite input has no meaningful fraction; it draws empty below.
  const bool non_finite = !std::isfinite(value) ||
                          !std::isfinite(min_value) ||
                          !std::isfinite(max_value);

  // Normalize value to 0-1 range
  float normalized =
      (max_value > min_value)
          ? std::clamp((value - min_value) / (max_value - min_value), 0.f, 1.f)
          : 0.f;
  const bool invalid = non_finite || !std::isfinite(normalized);
  if (invalid)
    normalized = 0.f;

  // Opt-in motion moves what is DRAWN. The returned value and the accessible
  // value stay the caller's, because a screen reader should not have to wait
  // out a tween to hear where the work actually is.
  const ValueMotion *vm = extensions_of<ValueMotion>(config);
  const bool indeterminate = vm && vm->indeterminate;
  float displayed = normalized;
  float phase = 0.f;
  if (vm) {
    auto &st = detail::advance_value_motion(entity, *vm, normalized, ctx.dt);
    displayed = std::clamp(st.displayed.value(), 0.f, 1.f);
    phase = st.phase;
  }

  // Fraction labels cast raw floats; clamp in double so the cast is in range.
  auto fraction_int = [](float f) {
    return static_cast<int>(std::clamp(
        static_cast<double>(f),
        static_cast<double>(std::numeric_limits<int>::min()),
        static_cast<double>(std::numeric_limits<int>::max())));
  };

  // Generate label text
  std::string label_text;
  switch (label_style) {
  case ProgressBarLabelStyle::Percentage:
    // Indeterminate means nobody knows a percentage to print.
    label_text = indeterminate ? ""
                 : invalid     ? "—"
                               : fmt::format("{}%",
                                             static_cast<int>(displayed * 100));
    break;
  case ProgressBarLabelStyle::Fraction:
    label_text =
        invalid ? "—"
                : fmt::format("{}/{}", fraction_int(value),
                              fraction_int(max_value));
    break;
  case ProgressBarLabelStyle::Custom:
    label_text = original_label;
    break;
  case ProgressBarLabelStyle::None:
  default:
    break;
  }

  // If there's an original label, prepend it
  if (!original_label.empty() && label_style != ProgressBarLabelStyle::Custom &&
      label_style != ProgressBarLabelStyle::None) {
    label_text = original_label + ": " + label_text;
  }

  // Track and fill are painted by this entity. They were child entities
  // sized percent(1.0) and percent(normalized) of it, which is where the
  // compounding bugs came from -- re-applying config.size to a child of an
  // already-config.size entity turned percent(0.7) into 0.7 * 0.7. A
  // fraction of the owner's final rect can't compound anything.
  auto track_corners = config.rounded_corners.value_or(RoundedCorners().get());
  // At 100% the fill covers the track exactly; one box, not two.
  const bool full = !indeterminate && displayed > 0.999f;
  auto &parts = entity.template addComponentIfMissing<HasWidgetParts>();
  parts.reset(HasWidgetParts::Kind::ProgressBar);

  auto track_config =
      ComponentConfig::inherit_from(config, "progress_track")
          .with_rounded_corners(RoundedCorners(track_corners));
  // The spelling circular_progress already uses: custom background is
  // the fill, border colour is the track. Without it, painted parts left
  // callers no public way to colour a bar.
  if (full && config.custom_color)
    track_config.with_custom_background(*config.custom_color);
  else if (!full && config.border_config && config.border_config->top.color.a)
    track_config.with_custom_background(config.border_config->top.color);
  else
    track_config.with_color_usage(full ? Theme::Usage::Primary
                                       : Theme::Usage::Secondary);
  track_config.without_border();
  parts.track = detail::widget_part_style(ctx, track_config);
  float fill_from = 0.f, fill_to = displayed;
  if (indeterminate) {
    constexpr float SEGMENT = 0.35f;
    const float left = phase * (1.f + SEGMENT) - SEGMENT;
    fill_from = std::max(0.f, left);
    fill_to = std::min(1.f, left + SEGMENT);
  }
  parts.fill_from = fill_from;
  parts.value = fill_to;
  parts.track_name = "progress_track";
  parts.fill_name = "progress_fill";

  // Something to show, and not just a repaint of the whole track.
  parts.has_fill = fill_to - fill_from > 0.001f && !full;
  if (parts.has_fill) {
    auto fill_corners = RoundedCorners(track_corners);
    // An edge in the middle of the track is sharp; one at the track's own
    // end keeps the track's rounding.
    if (fill_to < 0.99f)
      fill_corners.sharp(TOP_RIGHT).sharp(BOTTOM_RIGHT);
    if (fill_from > 0.01f)
      fill_corners.sharp(TOP_LEFT).sharp(BOTTOM_LEFT);
    auto fill_config = ComponentConfig::inherit_from(config, "progress_fill")
                           .with_rounded_corners(fill_corners);
    fill_config.without_border();
    if (!config.custom_color)
      fill_config.with_color_usage(Theme::Usage::Primary);
    parts.fill = detail::widget_part_style(ctx, fill_config);
  }

  // The label goes on the owner, which is the rect the label entity covered
  // exactly. Keeping it a real HasLabel is what preserves auto-contrast,
  // truncation, pseudo-locales and the e2e visible-text registry, none of
  // which a painted string would get. The tooltip fields come along
  // because apply_label owns them and the label config doesn't inherit
  // them.
  if (!label_text.empty()) {
    auto label_config = ComponentConfig::inherit_from(config, "progress_label")
                            .with_label(label_text)
                            .with_color_usage(Theme::Usage::None)
                            .with_auto_text_color(true);
    label_config.tooltip_text = config.tooltip_text;
    label_config.tooltip_delay = config.tooltip_delay;
    label_config.tooltip_placement = config.tooltip_placement;
    label_config.tooltip_font_size = config.tooltip_font_size;
    label_config.tooltip_padding = config.tooltip_padding;
    label_config.tooltip_gap = config.tooltip_gap;
    detail::apply_label(ctx, entity, label_config);
  }

  detail::apply_accessibility(
      entity, config, AccessibleRole::ProgressBar, original_label,
      fmt::format("{}%", static_cast<int>(normalized * 100)));
  return ElementResult{false, entity, normalized};
}


// Circular/radial progress indicator - displays a value from 0.0 to 1.0 as an
// arc Unlike progress_bar, this renders as a circular ring that fills clockwise
//
// Usage:
// ```cpp
// circular_progress(ctx, mk(parent),
//     0.75f,  // value 0-1
//     ComponentConfig{}
//         .with_size(pixels(80), pixels(80))
//         .with_custom_background(fill_color)
//         .with_border(track_color, 8.0f));  // border thickness = ring
//         thickness
// ```
ElementResult circular_progress(HasUIContext auto &ctx, EntityParent ep_pair,
                                float value,
                                ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  // Default to square size if not specified
  // Use styling defaults if available, otherwise scale to 720p baseline (50px)
  if (config.size.is_default) {
    auto &styling_defaults = UIStylingDefaults::get();
    if (auto def = styling_defaults.find_component_config(
            ComponentType::CircularProgress)) {
      config.size = def->size;
    } else {
      // Square aspect ratio, scales with resolution
      Size ring_size = h720(50.0f);
      config.with_size(ComponentSize{ring_size, ring_size});
    }
  }

  // Initialize component
  init_component(ctx, ep_pair, config, ComponentType::CircularProgress, false,
                 "circular_progress");

  // Clamp value; non-finite input draws empty.
  float normalized =
      std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;

  // Determine colors from config
  // Background color (from with_custom_background) = fill color
  // Border color (from with_border) = track color
  Color fill_color = colors::UI_GREEN;
  Color track_color = Color{128, 128, 128, 100};
  float thickness = 8.0f;

  if (config.color_usage == Theme::Usage::Custom &&
      config.custom_color.has_value()) {
    fill_color = config.custom_color.value();
  } else if (Theme::is_valid(config.color_usage)) {
    fill_color = ctx.theme.from_usage(config.color_usage);
  }

  if (config.border_config.has_value()) {
    track_color = config.border_config->uniform_color();
    const float screen_height = detail::measure_screen_dim(Axis::Y);
    thickness = resolve_to_pixels(
        config.border_config->uniform_thickness(), screen_height,
        entity.template get<UIComponent>().resolved_scaling_mode,
        ctx.theme.ui_scale, screen_height,
        detail::measure_screen_dim(Axis::X));
  }

  // Same opt-in as the bar, in the ring's own terms: a changed value tweens
  // the arc, and indeterminate is a quarter arc that keeps turning instead
  // of a value nobody has.
  const ValueMotion *vm = extensions_of<ValueMotion>(config);
  float displayed = normalized;
  float start = Degrees::top().value;
  if (vm) {
    auto &st = detail::advance_value_motion(entity, *vm, normalized, ctx.dt);
    if (vm->indeterminate) {
      displayed = 0.25f;
      start += st.phase * 360.f;
    } else {
      displayed = std::clamp(st.displayed.value(), 0.f, 1.f);
    }
  }

  // Store state on entity for rendering
  auto &state = entity.template addComponentIfMissing<HasCircularProgressState>(
      displayed, thickness);
  state.set_value(displayed)
      .set_thickness(thickness)
      .set_fill_color(fill_color)
      .set_track_color(track_color);
  // Only motion owns the start angle. Without it a caller who set one on the
  // state by hand keeps it, as they always have.
  if (vm)
    state.set_start_angle(Degrees(start));

  // Remove HasColor so the regular rectangle rendering doesn't draw a
  // background
  entity.removeComponentIfExists<HasColor>();
  // Also remove border so it doesn't render a rectangle border
  entity.removeComponentIfExists<HasBorder>();

  return ElementResult{false, entity, normalized};
}

struct DelayedBusy {
  float delay = 0.25f;
  float min_visible = 0.0f;
  float sweep_period = 1.0f;

  void start() {
    elapsed_time = 0.f;
    drain = 0.f;
    shown = false;
    finished = false;
    started = true;
  }

  void update(float dt) {
    if (!started) return;
    if (!std::isfinite(dt) || dt < 0.f) dt = 0.f;
    if (finished) {
      drain = std::max(0.f, drain - dt);
      return;
    }
    elapsed_time += dt;
    if (elapsed_time >= delay) shown = true;
  }

  void finish() {
    if (!started || finished) return;
    finished = true;
    if (shown) drain = std::max(0.f, delay + min_visible - elapsed_time);
  }

  [[nodiscard]] bool visible() const {
    return started && shown && (!finished || drain > 0.f);
  }

  [[nodiscard]] float indeterminate() const {
    const float period = sweep_period > 0.f ? sweep_period : 1.f;
    return std::fmod(elapsed_time / period, 1.f);
  }

  [[nodiscard]] float elapsed() const { return elapsed_time; }

private:
  float elapsed_time = 0.f;
  float drain = 0.f;
  bool shown = false;
  bool finished = false;
  bool started = false;
};

inline ElementResult
delayed_busy(HasUIContext auto &ctx, EntityParent ep_pair,
             DelayedBusy &busy, float value,
             ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);
  if (!busy.visible()) return ElementResult{false, entity};
  if (value >= 0.f)
    return progress_bar(ctx, ep_pair, value, std::move(config));
  return circular_progress(ctx, ep_pair, busy.indeterminate(),
                           std::move(config));
}


struct HasSkeletonState : BaseComponent {
  float phase = 0.f;
};

/// A placeholder block for content that has not arrived: a flat surface with
/// a soft band travelling across it. Size it like the thing it stands in for
/// and the layout does not move when the real content lands.
///
/// The band is decoration, so reduced and instant motion drop it and leave
/// the block. A screen that wants a label on it wants a progress bar.
ElementResult skeleton(HasUIContext auto &ctx, EntityParent ep_pair,
                       ComponentConfig config = ComponentConfig(),
                       float period = 1.0f) {
  auto [entity, parent] = deref(ep_pair);
  if (!Theme::is_valid(config.color_usage) &&
      config.color_usage != Theme::Usage::Custom)
    config.with_color_usage(Theme::Usage::Secondary);
  config.with_clip_children(true).with_skip_tabbing(true);
  auto block = div(ctx, ep_pair, config);

  auto &st = entity.template addComponentIfMissing<HasSkeletonState>();
  const float p = std::isfinite(period) && period > 0.f ? period : 1.f;
  st.phase = std::fmod(st.phase + detail::widget_dt(ctx.dt) / p, 1.f);
  if (motion::is_reduced() || motion::is_instant())
    return block;

  const Color base = config.resolve_background_color(ctx.theme);
  Color edge = colors::lighten(base, 0.3f);
  edge.a = 0;
  constexpr float band = 0.4f;
  div(ctx, mk(entity, 0),
      ComponentConfig{}
          .with_debug_name("skeleton_shimmer")
          .with_size(ComponentSize{percent(band), percent(1.0f)})
          .with_absolute_position()
          .with_margin(Margin{.left = percent(st.phase * (1.f + band) - band)})
          .with_gradient_stops({{0.f, edge},
                                {0.5f, colors::lighten(base, 0.3f)},
                                {1.f, edge}})
          .with_skip_tabbing(true)
          .with_ignore_pointer_events(true)
          .with_render_layer(config.render_layer + 1));
  return block;
}

struct HasHoldButtonState : BaseComponent {
  motion::Track<float> fill;
  bool holding = false;
  bool fired = false;
};

/// A button that has to be held. The fill reaches the far edge after
/// `seconds` of holding and drains when the press ends, which is how a
/// destructive confirm asks for intent without a second dialog.
///
/// Truthy on the one frame the hold completes; `.as<float>()` is the fill,
/// 0..1. Letting go, or sliding off the button, cancels it. Holding
/// WidgetPress while it has focus works too, so the control is not
/// pointer-only. The fill is essential motion -- it is the timer, so reduced
/// motion does not get to land it early.
ElementResult hold_button(HasUIContext auto &ctx, EntityParent ep_pair,
                          float seconds,
                          ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);
  const std::string label = config.label;
  config.label = "";
  // The fill is a fraction of the button, and the label is its own child, so
  // button padding would only leave a rim the fill never reaches.
  config.with_padding(Padding::all(pixels(0)));
  button(ctx, ep_pair, config);

  auto &st = entity.template addComponentIfMissing<HasHoldButtonState>();
  if (!st.fill.started())
    st.fill.from(0.f);

  bool pointer = ctx.mouse.left_down && ctx.was_active(entity.id);
  if (pointer && entity.has<UIComponent>() &&
      entity.get<UIComponent>().rect().width > 0.f)
    pointer = ui::detail::point_in_hit_rect(entity, entity.get<UIComponent>(),
                                            ctx.mouse.pos);
  using Action = typename std::decay_t<decltype(ctx)>::value_type;
  const bool key =
      ctx.has_focus(entity.id) && ctx.is_held_down(Action::WidgetPress);
  const bool held = (pointer || key) && !config.disabled;

  const float span = std::isfinite(seconds) ? std::max(seconds, 0.f) : 0.f;
  if (held && !st.holding && st.fill.value() < 1.f) {
    // Remaining time, not the whole span: a press that resumes a half-drained
    // fill keeps the same rate instead of suddenly crawling.
    st.fill.essential(true).to(
        1.f, motion::ease(span * (1.f - st.fill.value()), motion::linear()));
  } else if (!held && st.holding) {
    st.fired = false;
    st.fill.essential(false).to(0.f, motion::ease(0.15f,
                                                   motion::ease_out_strong()));
  }
  st.holding = held;
  st.fill.advance(detail::widget_dt(ctx.dt));
  const float progress = std::clamp(st.fill.value(), 0.f, 1.f);
  const bool completed = held && !st.fired && progress >= 1.f;
  if (completed)
    st.fired = true;

  if (progress > 0.001f)
    div(ctx, mk(entity, 10),
        ComponentConfig{}
            .with_debug_name("hold_fill")
            .with_size(ComponentSize{percent(progress), percent(1.0f)})
            .with_absolute_position()
            .with_custom_background(
                colors::lighten(config.resolve_background_color(ctx.theme), 0.35f))
            .with_skip_tabbing(true)
            .with_ignore_pointer_events(true)
            .with_render_layer(config.render_layer + 1));
  if (!label.empty())
    div(ctx, mk(entity, 11),
        ComponentConfig::inherit_from(config, "hold_label")
            .with_size(ComponentSize{percent(1.0f), percent(1.0f)})
            .with_label(label)
            .with_alignment(config.label_alignment == TextAlignment::None
                                ? TextAlignment::Center
                                : config.label_alignment)
            .with_align_items(AlignItems::Center)
            .with_color_usage(Theme::Usage::None)
            .with_skip_tabbing(true)
            .with_ignore_pointer_events(true)
            .with_render_layer(config.render_layer + 2));
  return ElementResult{completed, entity, progress};
}


/// Stepper — cycles through string options with < and > arrow buttons.
///
/// Renders: [ < ] [ current value ] [ > ]
/// With num_visible=3: [ < ] [ prev ] [ CURRENT ] [ next ] [ > ]
///
/// @param ctx The UI context
/// @param ep_pair Entity-parent pair for hierarchy
/// @param options The string options to cycle through
/// @param option_index Current selection index (mutated on arrow click)
/// @param config Optional ComponentConfig overrides
/// @param num_visible Number of items to show (1=current only,
/// 3=prev/current/next, etc.)
///        Always treated as odd; even values are clamped to the next odd
///        number.
/// @return ElementResult — true if value changed
///
/// Usage:
/// ```cpp
/// size_t idx = 0;
/// std::vector<std::string> opts = {"Low", "Medium", "High"};
/// if (stepper(ctx, mk(parent), opts, idx)) { /* changed */ }
/// // Show prev/current/next:
/// if (stepper(ctx, mk(parent), opts, idx, {}, 3)) { /* changed */ }
/// ```
// What a stepper does at its ends. Wrap is a list of difficulties, where
// High to Low in one press is the point. Clamp is a page number or a font
// size, where wrapping from 1 to 400 is a bug with an arrow on it: the end
// arrow is disabled, the keyboard stops, and a neighbour slot past the end
// is empty rather than showing the other end.
enum class StepperEnds { Wrap, Clamp };
// How a stepper draws the values beside the current one. Every field is
// optional: leave the struct empty and neighbors keep the muted theme colour
// at the stepper's own font size and opacity, exactly as before.
struct StepperNeighborStyle {
  std::optional<Color> text_color;
  std::optional<Size> font_size;
  // Clamped to 0..1 when applied, so a caller animating past the ends
  // doesn't get a wrapped alpha.
  std::optional<float> opacity;
};

namespace detail {
// The index one step along, or where it already was. Callers compare, so a
// clamped press at an end reports no change rather than a change to itself.
inline size_t stepped_index(size_t index, size_t count, int dir, bool wraps) {
  if (count == 0)
    return 0;
  if (wraps)
    return dir < 0 ? prev_index(index, count) : next_index(index, count);
  if (dir < 0)
    return index == 0 ? 0 : index - 1;
  return std::min(index + 1, count - 1);
}

// One stepper over a count and a label function. Numbers can use it without
// building a string for every value in their range.
template <typename LabelFn>
ElementResult stepper_count(HasUIContext auto &ctx, EntityParent ep_pair,
                            size_t count, size_t &option_index,
                            LabelFn &&label_for,
                            ComponentConfig config = ComponentConfig(),
                            size_t num_visible = 1,
                            StepperEnds ends = StepperEnds::Wrap,
                            StepperNeighborStyle neighbor_style = {}) {
  auto [entity, parent] = deref(ep_pair);
  const bool wraps = ends == StepperEnds::Wrap;
  // A stale index past a clamped range belongs at the end it fell off, not
  // folded back into the middle by a modulo nobody asked for.
  const auto settle = [&](size_t index) {
    return wraps ? index % count : std::min(index, count - 1);
  };

  if (count == 0) {
    if (entity.template has<HasStepperState>())
      entity.template get<HasStepperState>().num_options = 0;
    return {false, entity};
  }

  option_index = settle(option_index);

  // Default size: fit children
  if (config.size.is_default) {
    config.with_size(ComponentSize{children(default_component_size.x),
                                   children(default_component_size.y)});
  }

  // Row layout: [<] [value] [>]
  config.flex_direction = FlexDirection::Row;
  config.align_items = AlignItems::Center;
  config.justify_content = JustifyContent::SpaceBetween;

  init_component(ctx, ep_pair, config, ComponentType::Stepper, false,
                 "stepper");

  // State + keyboard + focus setup
  HasStepperState &stepperState = init_state<HasStepperState>(
      entity, [&](auto &) {}, option_index, count);
  if (!stepperState.changed_since) stepperState.index = option_index;
  stepperState.index =
      stepperState.changed_since ? settle(stepperState.index) : option_index;
  stepperState.num_options = count;
  stepperState.wraps = wraps;

  const auto step_value = [](Entity &ent, int dir) {
    auto &state = ent.get<HasStepperState>();
    if (state.num_options == 0)
      return;
    const size_t stepped =
        detail::stepped_index(state.index, state.num_options, dir, state.wraps);
    if (stepped == state.index)
      return;
    state.index = stepped;
    state.changed_since = true;
  };
  entity.addComponentIfMissing<ui::HasLeftRightListener>(step_value);
  entity.addComponentIfMissing<ui::HasValueListener>(step_value);

  // Shared arrow button config
  const float arrow_w = 24.0f;
  auto arrow_cfg = ComponentConfig::inherit_from(config, "stepper_arrow")
            .without_border()
                       .with_size(ComponentSize{pixels(arrow_w, 0.5f), percent(1.0f)})
                       .with_min_width(pixels(16.f))
                       .with_background(Theme::Usage::None)
                       .with_custom_text_color(ctx.theme.font_muted)
                       .with_alignment(TextAlignment::Center);

  const auto step = [&](int dir) {
    const size_t stepped = detail::stepped_index(
        stepperState.index, stepperState.num_options, dir, wraps);
    if (stepped == stepperState.index)
      return;
    stepperState.index = stepped;
    stepperState.changed_since = true;
  };
  const bool at_start = !wraps && stepperState.index == 0;

  // Left arrow <
  if (button(ctx, mk(entity),
             ComponentConfig{arrow_cfg}
                 .with_label("<")
                 .with_disabled(config.disabled || at_start)
                 .with_debug_name("stepper_left")))
    step(-1);

  // Value display — render num_visible labels centered on current selection
  // num_visible=1: just current
  // num_visible=3: prev, current, next
  // num_visible=5: prev2, prev1, current, next1, next2
  // Clamp even to next odd
  if (num_visible % 2 == 0)
    num_visible += 1;
  const size_t half = num_visible / 2;

  // Wrap labels in a container so the row layout stays [<] [labels] [>]
  // When more than one label is visible (prev/current/next), add a gap so the
  // labels don't run together — the container sizes to children(), so
  // SpaceAround has no free space to distribute on its own.
  auto labels_pair = mk(entity);
  // The whole label row slides, not just the centre value, so prev and next
  // stay in step with it when several are visible.
  float slide_x = 0.f, slide_fade = 1.f;
  if (config.widget_motion)
    std::tie(slide_x, slide_fade) = detail::index_slide_values(
        deref(labels_pair).first, stepperState.index % count, count,
        resolve_to_pixels(h720(24.0f), ctx.screen_height));
  auto label_container =
      hstack(ctx, labels_pair,
             ComponentConfig::inherit_from(config, "stepper_labels")
            .without_border()
                 .with_size(ComponentSize{children(), percent(1.0f)})
                 .with_justify_content(JustifyContent::SpaceAround)
                 .with_align_items(AlignItems::Center)
                 .with_gap(pixels(num_visible > 1 ? 12.0f : 0.0f))
                 .with_no_wrap()
                 .with_background(Theme::Usage::None)
                 .with_skip_tabbing(true)
                 .with_translate(pixels(slide_x), pixels(0.f))
                 .with_opacity(slide_fade)
                 .with_debug_name("stepper_labels"));

  for (size_t i = 0; i < num_visible; ++i) {
    // offset from center: -half .. 0 .. +half
    int offset = static_cast<int>(i) - static_cast<int>(half);
    size_t display_idx = stepperState.index;
    if (offset < 0) {
      for (int j = 0; j < -offset; ++j)
        display_idx = detail::prev_index(display_idx, stepperState.num_options);
    } else if (offset > 0) {
      for (int j = 0; j < offset; ++j)
        display_idx = detail::next_index(display_idx, stepperState.num_options);
    }

    bool is_center = (offset == 0);
    // Past a clamped end there is no neighbour, and showing the other end
    // would promise a press that does nothing. The slot is empty.
    const bool past_end =
        !wraps && (static_cast<std::int64_t>(stepperState.index) + offset < 0 ||
                   static_cast<std::int64_t>(stepperState.index) + offset >=
                       static_cast<std::int64_t>(count));
    ComponentConfig label_cfg =
        ComponentConfig::inherit_from(config, "stepper_value")
            .without_border()
            .with_label(past_end ? std::string{}
                                 : label_for(display_idx % count))
            .with_size(ComponentSize{children(), percent(1.0f)})
            .with_background(Theme::Usage::None)
            .with_custom_text_color(
                is_center ? ctx.theme.font
                          : neighbor_style.text_color.value_or(
                                ctx.theme.font_muted))
            .with_alignment(TextAlignment::Center)
            .with_skip_tabbing(true)
            .with_debug_name(is_center ? "stepper_value" : "stepper_neighbor");
    if (!is_center) {
      if (neighbor_style.font_size)
        label_cfg.with_font_size(*neighbor_style.font_size);
      if (neighbor_style.opacity)
        label_cfg.with_opacity(
            std::clamp(*neighbor_style.opacity, 0.f, 1.f));
    }
    div(ctx, mk(label_container.ent(), static_cast<int>(i)), label_cfg);
  }

  // Asked here, not beside at_start: a left press this frame may have
  // just stepped off the end.
  const bool at_end = !wraps && stepperState.index + 1 >= count;
  // Right arrow >
  if (button(ctx, mk(entity),
             ComponentConfig{arrow_cfg}
                 .with_label(">")
                 .with_disabled(config.disabled || at_end)
                 .with_debug_name("stepper_right")))
    step(1);

  apply_accessibility(entity, config, AccessibleRole::Stepper, config.label,
                      label_for(stepperState.index % count));
  // Write state back to caller
  option_index = stepperState.index;
  const bool changed = std::exchange(stepperState.changed_since, false);
  return ElementResult{changed, entity,
                       static_cast<int>(std::min<size_t>(
                           option_index,
                           static_cast<size_t>(
                               std::numeric_limits<int>::max())))};
}
} // namespace detail

template <typename Container>
ElementResult stepper(HasUIContext auto &ctx, EntityParent ep_pair,
                      const Container &options, size_t &option_index,
                      ComponentConfig config = ComponentConfig(),
                      size_t num_visible = 1,
                      StepperEnds ends = StepperEnds::Wrap,
                      StepperNeighborStyle neighbor_style = {}) {
  return detail::stepper_count(
      ctx, ep_pair, options.size(), option_index,
      [&](size_t i) { return std::string(options[i]); }, config, num_visible,
      ends, neighbor_style);
}

// Neighbour styling without restating the ends. Both pins put their new
// argument in this position, and both spellings are in use.
template <typename Container>
ElementResult stepper(HasUIContext auto &ctx, EntityParent ep_pair,
                      const Container &options, size_t &option_index,
                      ComponentConfig config, size_t num_visible,
                      StepperNeighborStyle neighbor_style) {
  return stepper(ctx, ep_pair, options, option_index, config, num_visible,
                 StepperEnds::Wrap, neighbor_style);
}

// A stepper over a signed range. The count and index stay in 64-bit space,
// so the full int span costs no option list and its endpoints don't overflow.
inline ElementResult integer_stepper(HasUIContext auto &ctx,
                                     EntityParent ep_pair, int &value,
                                     int min_value, int max_value,
                                     ComponentConfig config = ComponentConfig(),
                                     StepperEnds ends = StepperEnds::Wrap) {
  if (max_value < min_value)
    std::swap(min_value, max_value);
  value = std::clamp(value, min_value, max_value);
  const auto count = static_cast<size_t>(
      static_cast<std::int64_t>(max_value) - min_value + 1);
  size_t index = static_cast<size_t>(static_cast<std::int64_t>(value) -
                                     min_value);
  auto result = detail::stepper_count(
      ctx, ep_pair, count, index,
      [&](size_t i) {
        return std::to_string(static_cast<std::int64_t>(min_value) +
                              static_cast<std::int64_t>(i));
      },
      config, 1, ends);
  value = static_cast<int>(static_cast<std::int64_t>(min_value) +
                           static_cast<std::int64_t>(index));
  return result;
}


struct RatingOptions {
  RatingOptions() = default;
  RatingOptions(bool clear) : allow_clear(clear) {}
  bool allow_clear = true;
  bool read_only = false;
  std::optional<Color> filled_color;
  std::optional<Color> empty_color;
};

ElementResult rating(HasUIContext auto &ctx, EntityParent ep_pair, int &value,
                     int max_value = 5,
                     ComponentConfig config = ComponentConfig(),
                     RatingOptions options = {}) {
  const bool allow_clear = options.allow_clear;
  constexpr int MIN_MAX = 1;
  constexpr int MAX_MAX = 10;
  constexpr float DEFAULT_STAR = 36.f;
  constexpr float STAR_GAP = 4.f;

  auto [entity, parent] = deref(ep_pair);

  if (max_value < MIN_MAX || max_value > MAX_MAX) {
    log_warn("rating max_value {} out of range [{},{}]; clamped "
             "(component: {})",
             max_value, MIN_MAX, MAX_MAX, config.debug_name.c_str());
    max_value = std::clamp(max_value, MIN_MAX, MAX_MAX);
  }
  if (value < 0 || value > max_value) {
    log_warn("rating value {} out of range [0,{}]; clamped "
             "(component: {})",
             value, max_value, config.debug_name.c_str());
    value = std::clamp(value, 0, max_value);
  }

  if (config.flex_gap.value == 0.f)
    config.with_gap(pixels(STAR_GAP));
  // Logical throughout: the star size derived here goes back in as pixels().
  const ScalingMode rating_scaling =
      config.scaling_mode.value_or(
          ctx.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode));
  const auto logical = [&](const Size &size) {
    return resolve_to_logical_pixels(size, ctx.screen_width, rating_scaling,
                                     ctx.screen_height, ctx.screen_width);
  };
  const float gap = logical(config.flex_gap);
  auto pad_px = [&](const Size &s, float, float) {
    return resolves_without_tree(s.dim) ? logical(s) : 0.f;
  };
  const float pad_x = pad_px(config.padding.left, ctx.screen_width,
                             ctx.screen_height) +
                      pad_px(config.padding.right, ctx.screen_width,
                             ctx.screen_height);
  const float pad_y = pad_px(config.padding.top, ctx.screen_width,
                             ctx.screen_height) +
                      pad_px(config.padding.bottom, ctx.screen_width,
                             ctx.screen_height);

  float star = DEFAULT_STAR;
  if (!config.size.is_default && is_exact_size(config.size.y_axis.dim) &&
      config.size.y_axis.value > 0.f)
    star = std::max(0.f, logical(config.size.y_axis) - pad_y);
  if (!config.size.is_default && is_exact_size(config.size.x_axis.dim) &&
      config.size.x_axis.value > 0.f) {
    const float avail = logical(config.size.x_axis) - pad_x -
                        gap * static_cast<float>(max_value - 1);
    star = std::min(star,
                    std::max(0.f, avail / static_cast<float>(max_value)));
  }

  std::string original_label = config.label;
  config.label = "";
  config.flex_direction = FlexDirection::Row;
  config.align_items = AlignItems::Center;
  if (config.size.is_default) {
    config.with_size(ComponentSize{
        children(star * max_value + gap * (max_value - 1)),
        pixels(star + pad_y)});
  }
  init_component(ctx, ep_pair, config, ComponentType::Rating, false, "rating");

  HasTray &tray =
      detail::init_widget_tray(entity, config.disabled || options.read_only);
  bool changed = false;
  if (tray.navigation_delta != 0 && !config.disabled && !options.read_only) {
    const int next = std::clamp(value + tray.navigation_delta, 0, max_value);
    changed = next != value;
    value = next;
  }
  tray.navigation_delta = 0;
  tray.selection_index = std::clamp(value - 1, 0, max_value - 1);
  HasRatingState &state = entity.addComponentIfMissing<HasRatingState>();
  state.hover_value = -1;
  if (!config.disabled && !options.read_only)
    for (size_t i = 0; i < state.star_ids.size(); ++i)
      if (state.star_ids[i] == ctx.hot_id)
        state.hover_value = static_cast<int>(i) + 1;
  const int shown = state.hover_value >= 0 ? state.hover_value : value;
  state.star_ids.clear();

  const Color filled_color = options.filled_color.value_or(ctx.theme.accent);
  const Color empty_color =
      options.empty_color.value_or(ctx.theme.font_muted);
  for (int i = 0; i < max_value; ++i) {
    const bool filled = i < shown;
    auto star_config =
        ComponentConfig::inherit_from(config, fmt::format("rating star {}", i))
            .with_size(ComponentSize{pixels(star), pixels(star)})
            .with_label("")
            .with_background(Theme::Usage::None)
            .with_disabled(config.disabled)
            .with_debug_name(fmt::format("rating_star_{}", i))
            .with_accessible(AccessibleRole::Button,
                             fmt::format("Rate {} of {}", i + 1, max_value))
            .with_on_draw_fg([=](RectangleType r) {
              const Vector2Type center{r.x + r.width * 0.5f,
                                       r.y + r.height * 0.5f};
              const float outer = std::min(r.width, r.height) * 0.45f;
              const float inner = outer * 0.45f;
              std::array<Vector2Type, 10> points;
              for (int k = 0; k < 10; ++k) {
                const float angle =
                    -PI * 0.5f + static_cast<float>(k) * PI / 5.f;
                const float radius = k % 2 == 0 ? outer : inner;
                points[static_cast<size_t>(k)] =
                    Vector2Type{center.x + std::cos(angle) * radius,
                                center.y + std::sin(angle) * radius};
              }
              const Color color = filled ? filled_color : empty_color;
              for (int k = 0; k < 10; ++k) {
                const Vector2Type a =
                    points[static_cast<size_t>(k)];
                const Vector2Type b =
                    points[static_cast<size_t>((k + 1) % 10)];
                if (filled)
                  draw_triangle(center, a, b, color);
                else
                  draw_line_ex(a, b, std::max(1.f, outer * 0.1f), color);
              }
            });
    auto star_btn = options.read_only
                        ? div(ctx, mk(entity, i), star_config)
                        : button(ctx, mk(entity, i), star_config);
    if (options.read_only)
      star_btn.ent().template removeComponentIfExists<HasClickListener>();
    state.star_ids.push_back(star_btn.ent().id);
    star_btn.ent().template removeComponentIfExists<InFocusCluster>();
    if (!options.read_only && star_btn && !config.disabled) {
      int next = i + 1;
      if (allow_clear && next == value)
        next = 0;
      if (next != value) {
        value = next;
        changed = true;
      }
    }
  }

  detail::apply_accessibility(
      entity, config, AccessibleRole::Slider, original_label,
      fmt::format("{} of {}", value, max_value));
  tray.selection_index = std::clamp(value - 1, 0, max_value - 1);
  return ElementResult{changed, entity, value};
}


} // namespace imm

} // namespace ui

} // namespace afterhours
