#pragma once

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

// Absolute content coordinates; a detour suspends and restores it.
inline std::optional<std::array<int, 4>> &scissor() {
  static std::optional<std::array<int, 4>> active;
  return active;
}

} // namespace afterhours::draw_transform_detail
