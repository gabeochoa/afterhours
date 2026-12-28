#pragma once

// How many straight chords a curve of a given radius needs before a reader
// stops seeing the chords.
//
// This lives on its own because the backends include their drawing helpers
// before drawing_helpers.h, and every one of them has to answer the same
// question the same way. Two answers is how sokol ended up with a fixed 32
// for circles and a much coarser heuristic for rings, so a disc and the ring
// around it disagreed about where the rim was.

#include <algorithm>
#include <cmath>

namespace afterhours::arc {

// A chord sags inside the true circle by r(1 - cos(pi/n)) at its midpoint.
// Keeping that under a quarter of a pixel is below what one pixel of
// rasterisation can show, antialiased or not.
inline constexpr float kMaxSagitta = 0.25f;

// Small curves keep the count sokol always drew them with. A 4px dot needs a
// dozen chords by the arithmetic above, and dropping it to twelve would save
// twenty triangles nobody was measuring while moving pixels in every app
// that draws a status dot. So this only ever adds: nothing gets coarser or
// cheaper than it was, and a curve doesn't start growing until 32 chords can
// no longer hold the quarter pixel, around r=52.
inline constexpr int kMinSegments = 32;

// A ceiling because the radius is caller-supplied and a stray 1e9 shouldn't
// turn into a hundred thousand vertices. 256 chords holds the quarter pixel
// out past r=3300, which is larger than any window here.
inline constexpr int kMaxSegments = 256;

// Chords for a whole turn at this radius. A radius that isn't a positive
// finite number gets the floor rather than a NaN cast.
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

// Chords for part of a turn, at the same density. The floor scales with the
// sweep, so a 90-degree arc isn't handed a whole circle's worth of chords,
// and four is the least that still reads as a curve.
inline int segments_for_sweep(float radius, float sweep_degrees) {
  const float sweep = std::abs(sweep_degrees);
  if (!std::isfinite(sweep) || sweep <= 0.0f)
    return 4;
  const float share = std::min(sweep, 360.0f) / 360.0f;
  return std::max(4, static_cast<int>(std::ceil(
                         segments_for_radius(radius) * share)));
}

} // namespace afterhours::arc
