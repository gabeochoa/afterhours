#pragma once

#include <array>
#include <cmath>

#include "../animation.h"
#include "../ui_motion.h"

namespace afterhours {
namespace presets {

inline ui_motion::MotionRule fade_up(float distance = 12.f, float seconds = 0.5f, float delay = 0.f) {
  return {ui_motion::MotionTrigger::Appear,
          {.translate_y = {distance, 0.f}, .opacity = {0.f, 1.f}},
          motion::Timeline{.keys = {{0.f, 0.f}, {seconds, 1.f}}, .curve = motion::curves::ease_out_quad},
          delay};
}

inline ui_motion::MotionRule fade_in(float seconds = 0.25f, float delay = 0.f) {
  return {ui_motion::MotionTrigger::Appear, {.opacity = {0.f, 1.f}},
          motion::Timeline{.keys = {{0.f, 0.f}, {seconds, 1.f}}, .curve = motion::curves::ease_out_quad}, delay};
}

inline ui_motion::MotionRule pop_in(float from_scale = 0.3f, motion::Spring spring = motion::Spring::bouncy()) {
  return {ui_motion::MotionTrigger::Appear, {.scale = {from_scale, 1.f}, .opacity = {0.f, 1.f}}, spring};
}

inline ui_motion::MotionRule hover_lift(float pixels = 4.f, float scale = 1.05f,
                                 motion::Spring spring = motion::Spring::snappy()) {
  return {ui_motion::MotionTrigger::Hover, {.scale = scale, .translate_y = -pixels}, spring};
}

inline ui_motion::MotionRule press_squash(float scale = 0.92f, motion::Spring spring = motion::Spring::snappy()) {
  return {ui_motion::MotionTrigger::Press, {.scale = scale}, spring};
}

inline ui_motion::MotionRule slide_in(float from_x, float seconds = 0.25f, float delay = 0.f) {
  return {ui_motion::MotionTrigger::Appear, {.translate_x = {from_x, 0.f}, .opacity = {0.f, 1.f}},
          motion::Timeline{.keys = {{0.f, 0.f}, {seconds, 1.f}}, .curve = motion::curves::ease_out_quad}, delay};
}

inline motion::Timeline shake(float seconds = 0.28f) {
  return {.keys = {{0.f, 0.f}, {seconds * 0.2857f, 1.f}, {seconds * 0.5714f, -1.f}, {seconds * 0.7857f, 0.667f}, {seconds, 0.f}},
          .curve = motion::curves::ease_out_quad};
}

inline motion::Timeline spin(float seconds = 0.9f) {
  return {.keys = {{0.f, 0.f}, {seconds, 1.f}}, .repeat = motion::Timeline::Repeat::Loop};
}

inline motion::Timeline pulse(float seconds = 0.5f) {
  return {.keys = {{0.f, 0.f}, {seconds, 1.f}}, .repeat = motion::Timeline::Repeat::PingPong,
          .curve = motion::curves::ease_in_out_quad};
}

enum struct Direction { Left, Right, Up, Down };

// In from any side, in design units if the caller says so:
// slide_in(Direction::Down, h720(24)) arrives from below at any resolution.
inline ui_motion::MotionRule slide_in(Direction from, ui::Size distance,
                                      float seconds = 0.25f, float delay = 0.f) {
  ui_motion::MotionProps props;
  props.opacity = {0.f, 1.f};
  const ui::Size neg{distance.dim, -distance.value, distance.strictness,
                     distance.screen_reference, distance.adaptive_pixels};
  const ui::Size zero{distance.dim, 0.f, distance.strictness,
                      distance.screen_reference, std::nullopt};
  switch (from) {
  case Direction::Left: props.translate_x = {neg, zero}; break;
  case Direction::Right: props.translate_x = {distance, zero}; break;
  case Direction::Up: props.translate_y = {neg, zero}; break;
  case Direction::Down: props.translate_y = {distance, zero}; break;
  }
  return {ui_motion::MotionTrigger::Appear, props,
          motion::ease(seconds, motion::ease_out_strong()), delay};
}
inline ui_motion::MotionRule slide_in(Direction from, float pixels_ = 24.f,
                                      float seconds = 0.25f, float delay = 0.f) {
  return slide_in(from, ui::pixels(pixels_), seconds, delay);
}

// The timeline presets as rules, so a widget can carry them in its config
// instead of a hand-advanced track beside it.
inline ui_motion::MotionRule shake_rule(size_t stamp, float amplitude_px = 6.f,
                                        float seconds = 0.28f) {
  ui_motion::MotionRule r{ui_motion::MotionTrigger::Change,
                          {.translate_x = {0.f, amplitude_px}}, shake(seconds)};
  r.stamp = stamp;
  return r;
}
inline ui_motion::MotionRule spin_rule(float seconds = 0.9f) {
  return ui_motion::loop({.rotation = {0.f, 360.f}}, spin(seconds)).rule;
}
inline ui_motion::MotionRule pulse_rule(float to_scale = 1.08f,
                                        float seconds = 0.5f) {
  return ui_motion::loop({.scale = {1.f, to_scale}}, pulse(seconds)).rule;
}

} // namespace presets
} // namespace afterhours
