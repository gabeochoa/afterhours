#pragma once


#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <span>

#include "math3d.h"
#include "math_helpers.h"

namespace afterhours {

struct WaterWave {
  float amplitude = 0.f;
  float wavelength = 1.f;
  float dir_x = 1.f;
  float dir_z = 0.f;
  float speed = 0.f;
  float phase = 0.f;
  float steepness = 0.f;
};

struct WaterSurface {
  static constexpr int MAX_WAVES = 4;

  float base_height = 0.f;
  WaterWave waves[MAX_WAVES]{};
  int wave_count = 0;

  bool add_wave(const WaterWave &wave) {
    if (wave_count >= MAX_WAVES) return false;
    waves[wave_count++] = wave;
    return true;
  }

  static Vector2Type direction(const WaterWave &w) {
    const Vector2Type d{w.dir_x, w.dir_z};
    return vector2_length(d) < 1e-6f ? Vector2Type{0.f, 0.f}
                                      : vector2_normalize(d);
  }

  static float wave_phase(const WaterWave &w, float x, float z, float t) {
    if (w.wavelength <= 0.f) return w.phase + w.speed * t;
    const Vector2Type d = direction(w);
    return vector2_dot_product(d, {x, z}) * (2.f * PI / w.wavelength) +
           w.phase + w.speed * t;
  }

  [[nodiscard]] float sample_height(float x, float z, float t) const {
    float h = base_height;
    for (const WaterWave &w :
         std::span(waves).first(std::clamp(wave_count, 0, MAX_WAVES))) {
      if (w.wavelength <= 0.f || w.amplitude == 0.f) continue;
      h += w.amplitude * std::sin(wave_phase(w, x, z, t));
    }
    return h;
  }

  [[nodiscard]] Vector3Type sample_normal(float x, float z, float t) const {
    float gx = 0.f, gz = 0.f;
    for (const WaterWave &w :
         std::span(waves).first(std::clamp(wave_count, 0, MAX_WAVES))) {
      if (w.wavelength <= 0.f || w.amplitude == 0.f) continue;
      const Vector2Type dir = direction(w);
      float d = w.amplitude * (2.f * PI / w.wavelength) *
                std::cos(wave_phase(w, x, z, t));
      gx += d * dir.x;
      gz += d * dir.y;
    }
    return vector3_normalize({-gx, 1.f, -gz});
  }

  [[nodiscard]] Vector3Type sample_displaced(float x, float z, float t) const {
    float px = x, pz = z;
    for (const WaterWave &w :
         std::span(waves).first(std::clamp(wave_count, 0, MAX_WAVES))) {
      if (w.wavelength <= 0.f || w.amplitude == 0.f || w.steepness == 0.f) continue;
      const Vector2Type dir = direction(w);
      float shift = w.steepness * w.amplitude * std::cos(wave_phase(w, x, z, t));
      px += dir.x * shift;
      pz += dir.y * shift;
    }
    return {px, sample_height(x, z, t), pz};
  }
};

struct FloatingPose {
  Vector3Type position{};
  Vector3Type up{0.f, 1.f, 0.f};
  float pitch = 0.f;
  float roll = 0.f;
};

template <typename Surface>
concept FloatingHeightSampler =
    requires(const Surface &s, float x, float z, float t) {
      { s.sample_height(x, z, t) } -> std::convertible_to<float>;
    };

template <typename Surface>
concept FloatingNormalSampler =
    FloatingHeightSampler<Surface> &&
    requires(const Surface &s, float x, float z, float t) {
      { s.sample_normal(x, z, t) } -> std::convertible_to<Vector3Type>;
    };

template <FloatingHeightSampler Surface>
[[nodiscard]] float floating_height(const Surface &water, float cx, float cz,
                                    float t,
                                    std::span<const Vector3Type> offsets) {
  if (offsets.empty()) return water.sample_height(cx, cz, t);
  float sum = 0.f;
  for (Vector3Type o : offsets) sum += water.sample_height(cx + o.x, cz + o.z, t);
  return sum / static_cast<float>(offsets.size());
}

template <FloatingNormalSampler Surface>
[[nodiscard]] Vector3Type floating_up(const Surface &water, float cx, float cz,
                                      float t,
                                      std::span<const Vector3Type> offsets) {
  if (offsets.empty()) return water.sample_normal(cx, cz, t);
  Vector3Type sum{0.f, 0.f, 0.f};
  for (Vector3Type o : offsets)
    sum = vector3_add(sum, water.sample_normal(cx + o.x, cz + o.z, t));
  if (vector3_length_sqr(sum) >= 1e-12f)
    return vector3_normalize(sum);
  const Vector3Type centre = water.sample_normal(cx, cz, t);
  return vector3_length_sqr(centre) < 1e-12f ? Vector3Type{0.f, 1.f, 0.f}
                                              : vector3_normalize(centre);
}

// Independent pitch +X / roll +Z, no Euler composition; center.y ignored.
template <FloatingNormalSampler Surface>
[[nodiscard]] FloatingPose floating_pose(const Surface &water,
                                         Vector3Type center, float t,
                                         std::span<const Vector3Type> offsets,
                                         float height_offset = 0.f) {
  FloatingPose pose;
  pose.position = {center.x,
                   floating_height(water, center.x, center.z, t, offsets) + height_offset,
                   center.z};
  pose.up = floating_up(water, center.x, center.z, t, offsets);
  pose.pitch = std::atan2(pose.up.z, pose.up.y);
  pose.roll = std::atan2(-pose.up.x, pose.up.y);
  return pose;
}

[[nodiscard]] inline float settle_to_surface(float y, float target, float dt,
                                             float rate) {
  return math::damp(y, target, std::max(0.f, rate), std::max(0.f, dt));
}

}
