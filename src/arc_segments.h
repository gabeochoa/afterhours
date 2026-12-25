#pragma once

#include <algorithm>
#include <cmath>

namespace afterhours::arc {

// Sagitta under quarter pixel.
inline constexpr float kMaxSagitta = 0.25f;

// Old sokol floor: small pixels unmoved.
inline constexpr int kMinSegments = 32;

inline constexpr int kMaxSegments = 256;

// Non-finite gets floor, not NaN cast.
inline int segments_for_radius(float radius) {
  if (!std::isfinite(radius) || radius <= kMaxSagitta)
    return kMinSegments;
  const float half_angle = std::acos(1.0f - kMaxSagitta / radius);
  if (!(half_angle > 0.0f))
    return kMaxSegments;
  const float wanted =
      std::ceil(3.14159265358979323846f / half_angle);
  return std::clamp(static_cast<int>(wanted), kMinSegments, kMaxSegments);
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
