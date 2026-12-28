#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>

namespace afterhours::arc {

// Sagitta under quarter pixel.
inline constexpr float MAX_SAGITTA = 0.25f;

// Old sokol floor: small pixels unmoved.
inline constexpr int MIN_SEGMENTS = 32;

inline constexpr int MAX_SEGMENTS = 256;

// Non-finite gets floor, not NaN cast.
inline int segments_for_radius(float radius) {
  if (!std::isfinite(radius) || radius <= MAX_SAGITTA)
    return MIN_SEGMENTS;
  const float half_angle = std::acos(1.0f - MAX_SAGITTA / radius);
  if (!(half_angle > 0.0f))
    return MAX_SEGMENTS;
  const float wanted = std::ceil(std::numbers::pi_v<float> / half_angle);
  return std::clamp(static_cast<int>(wanted), MIN_SEGMENTS, MAX_SEGMENTS);
}

inline int segments_for_sweep(float radius, float sweep_degrees) {
  const float sweep = std::abs(sweep_degrees);
  if (!std::isfinite(sweep) || sweep <= 0.0f)
    return 4;
  const float share = std::min(sweep, 360.0f) / 360.0f;
  return std::max(4, static_cast<int>(std::ceil(
                         segments_for_radius(radius) * share)));
}

// Below chord/quadrant, shared density.
inline int sector_segments(float radius, float sweep_degrees, int segments) {
  const float sweep = std::abs(sweep_degrees);
  const int minimum = static_cast<int>(std::ceil(sweep / 90.0f));
  return segments >= minimum
             ? segments
             : std::max(minimum, segments_for_sweep(radius, sweep));
}

}
