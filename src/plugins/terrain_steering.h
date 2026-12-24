#pragma once

// Empty sampler: up/unchanged/integrate without snap.
// Bad eps defaults, negative step is zero, degenerate normal is flat.

#include <algorithm>
#include <cmath>
#include <functional>

#include "../developer.h"

namespace afterhours::terrain_steering {

using HeightSampler = std::function<float(float x, float z)>;

inline constexpr float kDefaultEps = 0.1f;
inline constexpr float kDegenerateLen = 1e-5f;

namespace detail {
inline Vector3Type normalize_or_up(Vector3Type n) {
  float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
  if (!(len >= kDegenerateLen)) return {0.f, 1.f, 0.f};
  return {n.x / len, n.y / len, n.z / len};
}
}

inline Vector3Type ground_normal(const HeightSampler &s, float x, float z,
                                 float eps = kDefaultEps) {
  if (!s) return {0.f, 1.f, 0.f};
  if (!(eps > 0.f)) eps = kDefaultEps;
  float dx = s(x + eps, z) - s(x - eps, z);
  float dz = s(x, z + eps) - s(x, z - eps);
  Vector3Type n{-dx, 2.f * eps, -dz};
  return detail::normalize_or_up(n);
}

inline float slope_degrees(Vector3Type n) {
  Vector3Type u = detail::normalize_or_up(n);
  return std::acos(std::clamp(u.y, -1.f, 1.f)) * RAD2DEG;
}

// Negative limit never passes.
inline bool can_climb(Vector3Type n, float max_slope_deg) {
  if (!(max_slope_deg >= 0.f)) return false;
  return slope_degrees(n) <= max_slope_deg;
}

inline Vector3Type align_velocity(Vector3Type desired, Vector3Type n) {
  float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
  if (!(len >= kDegenerateLen)) return desired;
  float ux = n.x / len, uy = n.y / len, uz = n.z / len;
  float d = desired.x * ux + desired.y * uy + desired.z * uz;
  return {desired.x - ux * d, desired.y - uy * d, desired.z - uz * d};
}

inline Vector3Type snap_to_ground(Vector3Type pos, const HeightSampler &s,
                                  float max_step) {
  if (!s) return pos;
  float limit = max_step >= 0.f ? max_step : 0.f;
  float step = std::clamp(s(pos.x, pos.z) - pos.y, -limit, limit);
  return {pos.x, pos.y + step, pos.z};
}

inline Vector3Type move_and_snap(Vector3Type pos, Vector3Type velocity,
                                 float dt, const HeightSampler &s,
                                 float max_step) {
  Vector3Type next{pos.x + velocity.x * dt, pos.y + velocity.y * dt,
                   pos.z + velocity.z * dt};
  return snap_to_ground(next, s, max_step);
}

}

// Compatibility alias; prefer terrain_steering.
namespace afterhours {
namespace terrain_steer = terrain_steering;
}
