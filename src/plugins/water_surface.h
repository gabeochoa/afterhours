#pragma once

// Water surface evaluation: pure math, no rendering or physics coupling.

#include <cmath>
#include <concepts>
#include <cstddef>
#include <span>

#include "../developer.h"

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

  // False when the wave is dropped past MAX_WAVES.
  bool add_wave(const WaterWave &wave) {
    if (wave_count >= MAX_WAVES) return false;
    waves[wave_count++] = wave;
    return true;
  }

  static float wave_phase(const WaterWave &w, float x, float z, float t) {
    if (w.wavelength <= 0.f) return w.phase + w.speed * t;
    float len = std::sqrt(w.dir_x * w.dir_x + w.dir_z * w.dir_z);
    if (len < 1e-6f) return w.phase + w.speed * t;
    float k = 2.f * PI / w.wavelength;
    return ((w.dir_x / len) * x + (w.dir_z / len) * z) * k + w.phase + w.speed * t;
  }

  [[nodiscard]] float sample_height(float x, float z, float t) const {
    float h = base_height;
    int n = wave_count < 0 ? 0 : (wave_count > MAX_WAVES ? MAX_WAVES : wave_count);
    for (int i = 0; i < n; i++) {
      const WaterWave &w = waves[i];
      if (w.wavelength <= 0.f || w.amplitude == 0.f) continue;
      h += w.amplitude * std::sin(wave_phase(w, x, z, t));
    }
    return h;
  }

  [[nodiscard]] Vector3Type sample_normal(float x, float z, float t) const {
    float gx = 0.f, gz = 0.f;
    int n = wave_count < 0 ? 0 : (wave_count > MAX_WAVES ? MAX_WAVES : wave_count);
    for (int i = 0; i < n; i++) {
      const WaterWave &w = waves[i];
      if (w.wavelength <= 0.f || w.amplitude == 0.f) continue;
      float len = std::sqrt(w.dir_x * w.dir_x + w.dir_z * w.dir_z);
      float dx = len < 1e-6f ? 0.f : w.dir_x / len;
      float dz = len < 1e-6f ? 0.f : w.dir_z / len;
      float k = 2.f * PI / w.wavelength;
      float d = w.amplitude * k * std::cos(wave_phase(w, x, z, t));
      gx += d * dx;
      gz += d * dz;
    }
    float inv = 1.f / std::sqrt(gx * gx + 1.f + gz * gz);
    return {-gx * inv, inv, -gz * inv};
  }

  [[nodiscard]] Vector3Type sample_displaced(float x, float z, float t) const {
    float px = x, pz = z;
    int n = wave_count < 0 ? 0 : (wave_count > MAX_WAVES ? MAX_WAVES : wave_count);
    for (int i = 0; i < n; i++) {
      const WaterWave &w = waves[i];
      if (w.wavelength <= 0.f || w.amplitude == 0.f || w.steepness == 0.f) continue;
      float len = std::sqrt(w.dir_x * w.dir_x + w.dir_z * w.dir_z);
      if (len < 1e-6f) continue;
      float shift = w.steepness * w.amplitude * std::cos(wave_phase(w, x, z, t));
      px += (w.dir_x / len) * shift;
      pz += (w.dir_z / len) * shift;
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

// A floating sampler is any surface with sample_height(x, z, t); floating_up
// and floating_pose also need sample_normal(x, z, t). WaterSurface above is
// the built-in sum-of-sines sampler, but a game with its own height source
// (a weather-driven sea, a heightmap, bounded water bodies) can pass a small
// adapter struct instead and reuse the floating
// math without adopting the sine model.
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
  for (Vector3Type o : offsets) {
    Vector3Type n = water.sample_normal(cx + o.x, cz + o.z, t);
    sum.x += n.x;
    sum.y += n.y;
    sum.z += n.z;
  }
  float len_sq = sum.x * sum.x + sum.y * sum.y + sum.z * sum.z;
  if (len_sq < 1e-12f) {
    Vector3Type centre = water.sample_normal(cx, cz, t);
    float cl = centre.x * centre.x + centre.y * centre.y + centre.z * centre.z;
    if (cl < 1e-12f) return {0.f, 1.f, 0.f};
    float ci = 1.f / std::sqrt(cl);
    return {centre.x * ci, centre.y * ci, centre.z * ci};
  }
  float inv = 1.f / std::sqrt(len_sq);
  return {sum.x * inv, sum.y * inv, sum.z * inv};
}

// pitch rotates about +X (atan2(up.z, up.y): a +Z upslope tilts negative),
// roll rotates about +Z (atan2(-up.x, up.y): a +X upslope tilts positive).
// Each derives independently from the averaged up vector; no Euler order is
// composed. center.y is ignored: position.y is the sampled surface height
// plus height_offset (negative sinks the centre like a draft, positive lifts
// it like freeboard).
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
  if (dt < 0.f) dt = 0.f;
  if (rate < 0.f) rate = 0.f;
  return target + (y - target) * std::exp(-rate * dt);
}

}
