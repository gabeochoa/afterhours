#pragma once

// The transform an offscreen detour draws under, for the one piece of state
// a matrix cannot carry: the scissor. Content keeps its absolute
// coordinates, the matrix moves it into the target, and a scissor asked
// for in content coordinates has to be moved and scaled by the same
// amount or it clips a rectangle nobody is drawing in.

#include <array>
#include <optional>
#include <vector>

namespace afterhours::draw_transform_detail {

struct Transform {
  float scale = 1.f;
  float x = 0.f; // content point that lands at the target's origin, negated
  float y = 0.f;
  bool active = false;
};

inline std::vector<Transform> &stack() {
  static std::vector<Transform> transforms;
  return transforms;
}
inline Transform current() {
  return stack().empty() ? Transform{} : stack().back();
}

// The scissor in absolute content coordinates, if one is up. A detour
// suspends it and puts it back for its composite: the target starts
// unclipped on sokol and inherits a framebuffer-relative rectangle on
// raylib, and neither is the rectangle the caller asked for.
inline std::optional<std::array<int, 4>> &scissor() {
  static std::optional<std::array<int, 4>> active;
  return active;
}

} // namespace afterhours::draw_transform_detail
