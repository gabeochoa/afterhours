#pragma once

// Load-time placement over terrain/water/canopy callbacks.
// A missing surface returns nullopt, not y=0.

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

#include "math3d.h"

namespace afterhours {
namespace world_anchor {

enum class Anchor {
  None,
  Terrain,
  TerrainMinFootprint,
  WaterSurface,
  WaterBed,
  NearestCanopy,
};

inline std::optional<Anchor> anchor_from_string(std::string_view text) {
  if (text == "none") return Anchor::None;
  if (text == "terrain") return Anchor::Terrain;
  if (text == "terrain_min_footprint") return Anchor::TerrainMinFootprint;
  if (text == "water_surface") return Anchor::WaterSurface;
  if (text == "water_bed") return Anchor::WaterBed;
  if (text == "nearest_canopy") return Anchor::NearestCanopy;
  return std::nullopt;
}

struct Surfaces {
  // nullopt means "not here": outside the level, or no water at that point.
  std::function<std::optional<float>(float x, float z)> terrain_height;
  std::function<std::optional<float>(float x, float z)> water_height;
  // Optional; otherwise derived from terrain_height.
  std::function<std::optional<Vec3>(float x, float z)> terrain_normal;
  std::function<std::vector<Vec3>(Vec3 around, float radius)> canopy_points;
};

struct Options {
  Vec2 half_extents{0.f, 0.f}; // footprint in local x/z, for the min anchor
  float yaw_deg = 0.f;
  std::optional<Vec3> point_at; // beats yaw_deg, and turns the footprint too
  float snap = 0.f;             // x/z grid, applied before sampling
  Vec3 offset{};                // applied last, in world space
  float normal_strength = 0.f;  // 0 stays upright, 1 sits flush on a slope
  float normal_epsilon = 0.5f;  // sample distance for a derived normal
  float canopy_radius = 10.f;
};

struct Placement {
  Vec3 position{};
  float yaw_deg = 0.f;
  Vec3 normal{0.f, 1.f, 0.f};
  Quat rotation{0.f, 0.f, 0.f, 1.f};
};

// Yaw 0 faces -z, matching raylib Y rotation / draw_model.
inline float yaw_towards(Vec3 from, Vec3 target) {
  const float dx = target.x - from.x;
  const float dz = target.z - from.z;
  return dx == 0.f && dz == 0.f
             ? 0.f
             : std::atan2(-dx, -dz) * 180.f / PI;
}

inline Vec3 forward_of(float yaw_deg) {
  const float r = yaw_deg * DEG2RAD;
  return {-std::sin(r), 0.f, -std::cos(r)};
}

namespace detail {

inline Quat rotation_of(float yaw_deg, Vec3 normal, float strength) {
  const Quat yaw = quat_axis_angle({0.f, 1.f, 0.f}, yaw_deg * DEG2RAD);
  if (strength <= 0.f)
    return yaw;
  const Quat flush =
      quaternion_from_vector3_to_vector3({0.f, 1.f, 0.f}, normal);
  const Quat tilt =
      slerp(quat_identity(), flush, std::clamp(strength, 0.f, 1.f));
  return quaternion_normalize(quaternion_multiply(tilt, yaw));
}

inline std::optional<Vec3> normal_at(const Surfaces &surfaces, float x, float z,
                                     float epsilon) {
  if (surfaces.terrain_normal)
    if (auto n = surfaces.terrain_normal(x, z))
      return vector3_normalize(*n);
  if (!surfaces.terrain_height || epsilon <= 0.f)
    return std::nullopt;
  const auto left = surfaces.terrain_height(x - epsilon, z);
  const auto right = surfaces.terrain_height(x + epsilon, z);
  const auto back = surfaces.terrain_height(x, z - epsilon);
  const auto front = surfaces.terrain_height(x, z + epsilon);
  if (!left || !right || !back || !front)
    return std::nullopt;
  return vector3_normalize(
      {(*left - *right) / (2.f * epsilon), 1.f,
       (*back - *front) / (2.f * epsilon)});
}

} // namespace detail

inline std::optional<Placement> anchor(const Surfaces &surfaces, Anchor kind,
                                       Vec3 position, Options options = {}) {
  if (options.snap > 0.f) {
    position.x = std::round(position.x / options.snap) * options.snap;
    position.z = std::round(position.z / options.snap) * options.snap;
  }
  const float yaw = options.point_at ? yaw_towards(position, *options.point_at)
                                     : options.yaw_deg;
  Placement out;
  out.yaw_deg = yaw;
  const auto sampled = [&](const auto &fn) -> std::optional<float> {
    return fn ? fn(position.x, position.z) : std::nullopt;
  };

  switch (kind) {
  case Anchor::None:
    break;
  case Anchor::Terrain:
  case Anchor::WaterSurface: {
    const auto y = sampled(kind == Anchor::Terrain ? surfaces.terrain_height
                                                    : surfaces.water_height);
    if (!y)
      return std::nullopt;
    position.y = *y;
    break;
  }
  case Anchor::TerrainMinFootprint: {
    if (!surfaces.terrain_height)
      return std::nullopt;
    // 3x3 turned footprint; the minimum buries the foundation.
    const Vec3 forward = forward_of(yaw);
    const Vec3 right{-forward.z, 0.f, forward.x};
    std::optional<float> lowest;
    for (float fx : {-1.f, 0.f, 1.f})
      for (float fz : {-1.f, 0.f, 1.f}) {
        const Vec3 p = vector3_add(
            position, vector3_add(vector3_scale(right, fx * options.half_extents.x),
                                  vector3_scale(forward, -fz * options.half_extents.y)));
        if (const auto y = surfaces.terrain_height(p.x, p.z))
          lowest = lowest ? std::min(*lowest, *y) : y;
      }
    if (!lowest)
      return std::nullopt;
    position.y = *lowest;
    break;
  }
  case Anchor::WaterBed: {
    if (!sampled(surfaces.water_height))
      return std::nullopt;
    const auto y = sampled(surfaces.terrain_height);
    if (!y)
      return std::nullopt;
    position.y = *y;
    break;
  }
  case Anchor::NearestCanopy: {
    if (!surfaces.canopy_points)
      return std::nullopt;
    std::optional<Vec3> best;
    for (Vec3 point : surfaces.canopy_points(position, options.canopy_radius)) {
      const float dx = point.x - position.x;
      const float dz = point.z - position.z;
      if (dx * dx + dz * dz > options.canopy_radius * options.canopy_radius)
        continue;
      if (!best || vector3_distance(point, position) <
                       vector3_distance(*best, position))
        best = point;
    }
    if (!best)
      return std::nullopt;
    position = *best;
    break;
  }
  }

  if ((kind == Anchor::Terrain || kind == Anchor::TerrainMinFootprint ||
       kind == Anchor::WaterBed) &&
      options.normal_strength > 0.f) {
    if (const auto n = detail::normal_at(surfaces, position.x, position.z,
                                         options.normal_epsilon))
      out.normal = *n;
  }
  out.position = vector3_add(position, options.offset);
  out.rotation = detail::rotation_of(yaw, out.normal, options.normal_strength);
  return out;
}

struct Door {
  Vec3 sill{};       // centre of the threshold, at its top
  float yaw_deg = 0.f; // the way the door faces, which is where steps go
  float width = 1.f;
};

struct StepOptions {
  float max_rise = 0.18f;
  float run = 0.28f; // tread depth
};

struct Step {
  Vec3 center{};
  Vec3 size{}; // local: width, height, tread depth
  float yaw_deg = 0.f;
  float top = 0.f;
};

struct Steps {
  std::vector<Step> steps; // nearest the door first
  float rise = 0.f;
  Vec3 ground{}; // where a player stands before the first step
};

// Even rises; ground is resampled where the steps land (slopes).
inline std::optional<Steps> auto_steps(const Surfaces &surfaces, Door door,
                                       StepOptions options = {}) {
  if (!surfaces.terrain_height || options.max_rise <= 0.f || options.run <= 0.f)
    return std::nullopt;
  const Vec3 outward = forward_of(door.yaw_deg);
  float distance = options.run;
  Vec3 ground = door.sill;
  int rises = 0;
  for (int i = 0; i < 4; i++) {
    const Vec3 at = vector3_add(door.sill, vector3_scale(outward, distance));
    const auto y = surfaces.terrain_height(at.x, at.z);
    if (!y)
      return std::nullopt;
    ground = {at.x, *y, at.z};
    const float height = door.sill.y - *y;
    if (height < -0.02f)
      return std::nullopt; // buried sill: the level data is wrong
    rises = std::max(0, static_cast<int>(std::ceil(height / options.max_rise)));
    const float landed = static_cast<float>(std::max(0, rises - 1)) * options.run +
                         options.run * 0.5f;
    if (std::fabs(landed - distance) < 0.001f)
      break;
    distance = landed;
  }
  Steps out;
  out.ground = ground;
  if (rises <= 1)
    return out; // one comfortable step up needs no geometry
  out.rise = (door.sill.y - ground.y) / static_cast<float>(rises);
  for (int i = 0; i < rises - 1; i++) {
    const float at = (static_cast<float>(i) + 0.5f) * options.run;
    const Vec3 xz = vector3_add(door.sill, vector3_scale(outward, at));
    const float top = door.sill.y - out.rise * static_cast<float>(i + 1);
    const auto sampled = surfaces.terrain_height(xz.x, xz.z);
    const float base = std::min(sampled.value_or(ground.y), top - 0.02f);
    out.steps.push_back(Step{{xz.x, (top + base) / 2.f, xz.z},
                             {door.width, top - base, options.run},
                             door.yaw_deg, top});
  }
  return out;
}

} // namespace world_anchor
} // namespace afterhours
