#pragma once

#include <array>
#include <cmath>

#include "../animation.h"
#include "../animation/presets.h"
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

// shake, spin and pulse live in ../animation/presets.h now, because they are
// only Timelines and a game without UI shouldn't include this header to get
// them. The include above keeps this path working for everyone already here.

} // namespace presets
} // namespace afterhours
