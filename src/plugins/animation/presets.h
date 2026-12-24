#pragma once

#include "timeline.h"

// The presets that are only a Timeline, with no UI anywhere near them.
//
// tetr has no UI at all and wanted shake for its camera, but shake lived in
// animation_presets/basic_presets.h beside the MotionRule presets, and that
// header includes ui_motion.h, which brings the UI context with it. Copying
// five keyframes by hand was cheaper than that include, so tetr copied them.
// This header includes timeline.h and nothing else, so a camera, a particle
// or a sprite can take a preset without taking a widget tree. The old path
// still forwards here, and tests/timeline_presets_test.cpp has the Makefile
// check the dependency file, because "UI-free" is a property an include
// added later would quietly take away.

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
