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

#include "imm_primitives.h"
#include "imm_layout.h"
#include "imm_controls.h"

namespace afterhours {

namespace ui {

namespace imm {

// The parts of a composite take a theme usage by default, but setting one
// clobbers a colour the caller inherited down: with_color_usage leaves
// custom_color populated and unread. Only fill in the default.
inline void default_color_usage(ComponentConfig &cfg, Theme::Usage usage) {
  if (!cfg.custom_color.has_value())
    cfg.with_color_usage(usage);
}

ElementResult slider(UIContextCore &ctx, EntityParent ep_pair,
                     float &owned_value,
                     ComponentConfig config = ComponentConfig(),
                     SliderHandleValueLabelPosition handle_label_position =
                         SliderHandleValueLabelPosition::None);

ElementResult slider(HasUIContext auto &ctx, EntityParent ep_pair,
                     float &owned_value,
                     ComponentConfig config = ComponentConfig(),
                     SliderHandleValueLabelPosition handle_label_position =
                         SliderHandleValueLabelPosition::None) {
  return slider(ctx.core(), ep_pair, owned_value, std::move(config),
                handle_label_position);
}


ElementResult pagination(UIContextCore &ctx, EntityParent ep_pair,
                         detail::StringList options, size_t &option_index,
                         ComponentConfig config = ComponentConfig());

template <typename Container>
ElementResult pagination(HasUIContext auto &ctx, EntityParent ep_pair,
                         const Container &options, size_t &option_index,
                         ComponentConfig config = ComponentConfig()) {
  return pagination(ctx.core(), ep_pair, detail::string_list(options),
                    option_index, std::move(config));
}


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
    UIContextCore &ctx, EntityParent ep_pair, float value,
    ComponentConfig config = ComponentConfig(),
    ProgressBarLabelStyle label_style = ProgressBarLabelStyle::Percentage,
    float min_value = 0.f, float max_value = 1.f);

ElementResult progress_bar(
    HasUIContext auto &ctx, EntityParent ep_pair, float value,
    ComponentConfig config = ComponentConfig(),
    ProgressBarLabelStyle label_style = ProgressBarLabelStyle::Percentage,
    float min_value = 0.f, float max_value = 1.f) {
  return progress_bar(ctx.core(), ep_pair, value, std::move(config),
                      label_style, min_value, max_value);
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
ElementResult circular_progress(UIContextCore &ctx, EntityParent ep_pair,
                                float value,
                                ComponentConfig config = ComponentConfig());

ElementResult circular_progress(HasUIContext auto &ctx, EntityParent ep_pair,
                                float value,
                                ComponentConfig config = ComponentConfig()) {
  return circular_progress(ctx.core(), ep_pair, value, std::move(config));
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

ElementResult delayed_busy(UIContextCore &ctx, EntityParent ep_pair,
                           DelayedBusy &busy, float value,
                           ComponentConfig config = ComponentConfig());

inline ElementResult delayed_busy(HasUIContext auto &ctx, EntityParent ep_pair,
                                  DelayedBusy &busy, float value,
                                  ComponentConfig config = ComponentConfig()) {
  return delayed_busy(ctx.core(), ep_pair, busy, value, std::move(config));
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
namespace detail {
// One stepper over a count and a label function. Numbers can use it without
// building a string for every value in their range.
ElementResult stepper_count(UIContextCore &ctx, EntityParent ep_pair,
                            size_t count, size_t &option_index,
                            LabelSource label_for,
                            ComponentConfig config = ComponentConfig(),
                            size_t num_visible = 1);

template <typename LabelFn>
ElementResult stepper_count(HasUIContext auto &ctx, EntityParent ep_pair,
                            size_t count, size_t &option_index,
                            LabelFn &&label_for,
                            ComponentConfig config = ComponentConfig(),
                            size_t num_visible = 1) {
  return stepper_count(ctx.core(), ep_pair, count, option_index,
                       label_source(label_for), std::move(config), num_visible);
}
} // namespace detail

ElementResult stepper(UIContextCore &ctx, EntityParent ep_pair,
                      detail::StringList options, size_t &option_index,
                      ComponentConfig config = ComponentConfig(),
                      size_t num_visible = 1);

template <typename Container>
ElementResult stepper(HasUIContext auto &ctx, EntityParent ep_pair,
                      const Container &options, size_t &option_index,
                      ComponentConfig config = ComponentConfig(),
                      size_t num_visible = 1) {
  return stepper(ctx.core(), ep_pair, detail::string_list(options),
                 option_index, std::move(config), num_visible);
}

// A stepper over a signed range. The count and index stay in 64-bit space,
// so the full int span costs no option list and its endpoints don't overflow.
ElementResult integer_stepper(UIContextCore &ctx, EntityParent ep_pair,
                              int &value, int min_value, int max_value,
                              ComponentConfig config = ComponentConfig());

inline ElementResult
integer_stepper(HasUIContext auto &ctx, EntityParent ep_pair, int &value,
                int min_value, int max_value,
                ComponentConfig config = ComponentConfig()) {
  return integer_stepper(ctx.core(), ep_pair, value, min_value, max_value,
                         std::move(config));
}


struct RatingOptions {
  RatingOptions() = default;
  RatingOptions(bool clear) : allow_clear(clear) {}
  bool allow_clear = true;
  bool read_only = false;
  std::optional<Color> filled_color;
  std::optional<Color> empty_color;
};

ElementResult rating(UIContextCore &ctx, EntityParent ep_pair, int &value,
                     int max_value = 5,
                     ComponentConfig config = ComponentConfig(),
                     RatingOptions options = {});

ElementResult rating(HasUIContext auto &ctx, EntityParent ep_pair, int &value,
                     int max_value = 5,
                     ComponentConfig config = ComponentConfig(),
                     RatingOptions options = {}) {
  return rating(ctx.core(), ep_pair, value, max_value, std::move(config),
                options);
}


} // namespace imm

} // namespace ui

} // namespace afterhours

#ifndef AH_COMPILED
#include "imm_value_impl.h"
#endif
