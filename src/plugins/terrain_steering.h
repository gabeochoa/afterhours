#pragma once

// Ground-aligned movement helpers over a height sampler.
//
//   HeightSampler ground = [](float x, float z) { return height_at(x, z); };
//   Vector3Type n = terrain_steering::ground_normal(ground, x, z);
//   Vector3Type v = terrain_steering::align_velocity(desired, n);
//   Vector3Type p = terrain_steering::move_and_snap(pos, v, dt, ground, 0.5f);
//
// The sampler is any callable returning ground height for (x, z), so a
// heightfield or mesh callback plugs in. Movement only — no character
// controller or collision.
//
// Input guards (all functions are safe to call with bad inputs):
// - An empty HeightSampler never throws: ground_normal returns up (0,1,0),
//   snap_to_ground returns pos unchanged, move_and_snap integrates without
//   snapping.
// - eps <= 0 in ground_normal falls back to kDefaultEps (a non-positive step
//   would divide by zero at 0 or flip the normal's y sign when negative).
// - max_step < 0 in snap_to_ground / move_and_snap behaves as 0 (no vertical
//   snap); negative bounds would violate std::clamp's lo <= hi precondition.
// - align_velocity / slope_degrees / can_climb normalize their normal first,
//   so a non-unit normal still gives the right plane/angle; a degenerate
//   (near-zero-length) normal reads as flat: slope 0, velocity unchanged.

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
} // namespace detail

// Central-difference ground normal, normalized. s must be callable; empty
// returns up. eps must be > 0; non-positive falls back to kDefaultEps.
inline Vector3Type ground_normal(const HeightSampler &s, float x, float z,
                                 float eps = kDefaultEps) {
  if (!s) return {0.f, 1.f, 0.f};
  if (!(eps > 0.f)) eps = kDefaultEps;
  float dx = s(x + eps, z) - s(x - eps, z);
  float dz = s(x, z + eps) - s(x, z - eps);
  Vector3Type n{-dx, 2.f * eps, -dz};
  return detail::normalize_or_up(n);
}

// Slope angle in degrees from the +y axis. n need not be unit length; it is
// normalized first. Degenerate normals read as 0 (flat).
inline float slope_degrees(Vector3Type n) {
  Vector3Type u = detail::normalize_or_up(n);
  return std::acos(std::clamp(u.y, -1.f, 1.f)) * RAD2DEG;
}

// True when the slope is within max_slope_deg. A negative limit never passes.
inline bool can_climb(Vector3Type n, float max_slope_deg) {
  if (!(max_slope_deg >= 0.f)) return false;
  return slope_degrees(n) <= max_slope_deg;
}

// Project desired velocity onto the plane with normal n. n need not be unit
// length; it is normalized first. A degenerate normal returns desired as-is.
inline Vector3Type align_velocity(Vector3Type desired, Vector3Type n) {
  float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
  if (!(len >= kDegenerateLen)) return desired;
  float ux = n.x / len, uy = n.y / len, uz = n.z / len;
  float d = desired.x * ux + desired.y * uy + desired.z * uz;
  return {desired.x - ux * d, desired.y - uy * d, desired.z - uz * d};
}

// Move pos.y toward the sampled ground by at most max_step. Empty sampler
// returns pos unchanged; max_step < 0 behaves as 0 (no snap).
inline Vector3Type snap_to_ground(Vector3Type pos, const HeightSampler &s,
                                  float max_step) {
  if (!s) return pos;
  float limit = max_step >= 0.f ? max_step : 0.f;
  float step = std::clamp(s(pos.x, pos.z) - pos.y, -limit, limit);
  return {pos.x, pos.y + step, pos.z};
}

// Integrate pos by velocity * dt, then snap_to_ground (same guards apply).
inline Vector3Type move_and_snap(Vector3Type pos, Vector3Type velocity,
                                 float dt, const HeightSampler &s,
                                 float max_step) {
  Vector3Type next{pos.x + velocity.x * dt, pos.y + velocity.y * dt,
                   pos.z + velocity.z * dt};
  return snap_to_ground(next, s, max_step);
}

} // namespace afterhours::terrain_steering

// Compatibility alias: the header was first introduced as terrain_steer while
// the file is terrain_steering.h. Prefer afterhours::terrain_steering.
namespace afterhours {
namespace terrain_steer = terrain_steering;
}
