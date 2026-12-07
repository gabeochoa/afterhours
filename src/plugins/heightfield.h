#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

#include "../developer.h"

namespace afterhours {

// The one height-sampling definition: character3d's motor uses it today and
// collision3d's heightfield shape (R-187) adapts it instead of keeping its
// own sampler/normal copy.
using HeightSampler = std::function<float(float x, float z)>;

struct GroundHit {
  float height = 0.f;
  Vector3Type normal{0.f, 1.f, 0.f};
  float slope_deg = 0.f;
  bool walkable = false;
};

namespace detail {

inline Vector3Type normal_from_gradient(float dx, float dz) {
  Vector3Type n{-dx, 1.f, -dz};
  float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
  return len > 0.f ? Vector3Type{n.x / len, n.y / len, n.z / len}
                   : Vector3Type{0.f, 1.f, 0.f};
}

} // namespace detail

inline Vector3Type heightfield_normal(const HeightSampler &sample, float x,
                                      float z, float eps = 0.1f) {
  if (!sample) return {0.f, 1.f, 0.f};
  float e = eps > 0.f ? eps : 0.1f;
  float dx = (sample(x + e, z) - sample(x - e, z)) / (2.f * e);
  float dz = (sample(x, z + e) - sample(x, z - e)) / (2.f * e);
  return detail::normal_from_gradient(dx, dz);
}

inline float heightfield_slope_deg(Vector3Type normal) {
  return std::acos(std::clamp(normal.y, -1.f, 1.f)) * RAD2DEG;
}

inline GroundHit sample_ground(const HeightSampler &sample, float x, float z,
                               float max_slope_deg, float eps = 0.1f) {
  GroundHit hit;
  if (!sample) return hit;
  hit.height = sample(x, z);
  hit.normal = heightfield_normal(sample, x, z, eps);
  hit.slope_deg = heightfield_slope_deg(hit.normal);
  hit.walkable = hit.slope_deg <= max_slope_deg;
  return hit;
}

struct Heightfield {
  int cols = 0, rows = 0;
  float cell = 1.f;
  float origin_x = 0.f, origin_z = 0.f;
  std::vector<float> heights;

  Heightfield() = default;
  Heightfield(int cols, int rows, float cell, std::vector<float> heights,
              float origin_x = 0.f, float origin_z = 0.f)
      : cols(cols), rows(rows), cell(cell > 0.f ? cell : 1.f),
        origin_x(origin_x), origin_z(origin_z), heights(std::move(heights)) {}

  [[nodiscard]] bool valid() const {
    return cols >= 2 && rows >= 2 &&
           heights.size() >= static_cast<size_t>(cols) * rows;
  }

  [[nodiscard]] float height_at_grid(int col, int row) const {
    if (!valid()) return 0.f;
    col = std::clamp(col, 0, cols - 1);
    row = std::clamp(row, 0, rows - 1);
    return heights[static_cast<size_t>(row) * cols + col];
  }

  [[nodiscard]] float sample_height(float x, float z) const {
    if (!valid()) return 0.f;
    float gx = std::clamp((x - origin_x) / cell, 0.f, float(cols - 1));
    float gz = std::clamp((z - origin_z) / cell, 0.f, float(rows - 1));
    int c0 = int(gx), r0 = int(gz);
    int c1 = std::min(c0 + 1, cols - 1), r1 = std::min(r0 + 1, rows - 1);
    float fx = gx - float(c0), fz = gz - float(r0);
    float top =
        height_at_grid(c0, r0) * (1.f - fx) + height_at_grid(c1, r0) * fx;
    float bot =
        height_at_grid(c0, r1) * (1.f - fx) + height_at_grid(c1, r1) * fx;
    return top * (1.f - fz) + bot * fz;
  }

  // Border-aware: the stencil shrinks to one-sided at the field edge so edge
  // slopes are not halved by clamping.
  [[nodiscard]] Vector3Type normal_at(float x, float z) const {
    if (!valid()) return {0.f, 1.f, 0.f};
    float min_x = origin_x, max_x = origin_x + float(cols - 1) * cell;
    float min_z = origin_z, max_z = origin_z + float(rows - 1) * cell;
    float cx = std::clamp(x, min_x, max_x), cz = std::clamp(z, min_z, max_z);
    float x0 = std::max(cx - cell, min_x), x1 = std::min(cx + cell, max_x);
    float z0 = std::max(cz - cell, min_z), z1 = std::min(cz + cell, max_z);
    float dx = (sample_height(x1, z) - sample_height(x0, z)) / (x1 - x0);
    float dz = (sample_height(x, z1) - sample_height(x, z0)) / (z1 - z0);
    return detail::normal_from_gradient(dx, dz);
  }

  // Borrows this field: it must outlive the returned sampler.
  [[nodiscard]] HeightSampler as_sampler() const {
    return [this](float x, float z) { return sample_height(x, z); };
  }
};

inline GroundHit sample_ground(const Heightfield &field, float x, float z,
                               float max_slope_deg) {
  GroundHit hit;
  hit.height = field.sample_height(x, z);
  hit.normal = field.normal_at(x, z);
  hit.slope_deg = heightfield_slope_deg(hit.normal);
  hit.walkable = hit.slope_deg <= max_slope_deg;
  return hit;
}

} // namespace afterhours
