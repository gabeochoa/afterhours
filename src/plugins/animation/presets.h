#pragma once

#include "timeline.h"

namespace afterhours {
namespace presets {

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

} // namespace presets
} // namespace afterhours
