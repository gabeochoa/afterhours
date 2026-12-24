#pragma once

// Shared outline for four radii and a curve; legacy single-radius calls
// don't go through it, so existing widgets keep their exact backend calls.

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>

#include "developer.h"

namespace afterhours {

struct CornerRadii { // pixels
  float tl = 0.f, tr = 0.f, br = 0.f, bl = 0.f;

  static constexpr CornerRadii all(float r) { return {r, r, r, r}; }
  static CornerRadii from_roundness(RectangleType rect, float roundness) {
    return all(std::clamp(roundness, 0.f, 1.f) *
               std::min(rect.width, rect.height) * .5f);
  }
  bool any() const { return tl > 0.f || tr > 0.f || br > 0.f || bl > 0.f; }
  // Backend mask bits: 3 top-left, 2 top-right, 1 bottom-left, 0 bottom-right.
  CornerRadii masked(std::bitset<4> corners) const {
    return {corners.test(3) ? tl : 0.f, corners.test(2) ? tr : 0.f,
            corners.test(0) ? br : 0.f, corners.test(1) ? bl : 0.f};
  }
  // A sharp corner stays sharp when the rect grows.
  CornerRadii offset(float d) const {
    const auto one = [d](float r) { return r > 0.f ? std::max(0.f, r + d) : 0.f; };
    return {one(tl), one(tr), one(br), one(bl)};
  }
  CornerRadii scaled(float s) const { return {tl * s, tr * s, br * s, bl * s}; }
  bool operator==(const CornerRadii &) const = default;
};

enum class CornerCurve : unsigned char { Circular, Continuous };

struct CornerShape {
  CornerRadii radii;
  CornerCurve curve = CornerCurve::Circular;
};

struct RoundedOutline {
  std::array<Vector2Type, 4 * 65> points{};
  size_t count = 0;
  int steps = 0;        // per corner
  CornerRadii radii;    // after clamping
  float extension = 1.f; // continuous tangent multiplier actually used
};

namespace detail {
// Largest factor <= `limit` whose adjacent corners still fit every side.
inline float corner_side_limit(RectangleType rect, CornerRadii r, float limit) {
  const auto side = [&](float length, float a, float b) {
    if (a + b > 0.f) limit = std::min(limit, length / (a + b));
  };
  side(rect.width, r.tl, r.tr); side(rect.height, r.tr, r.br);
  side(rect.width, r.bl, r.br); side(rect.height, r.tl, r.bl);
  return limit;
}
} // namespace detail

// CSS rule: one factor for all four, so a tight pane keeps the ratio.
inline CornerRadii clamp_corner_radii(RectangleType rect, CornerRadii radii) {
  const auto sane = [](float r) { return r > 0.f && std::isfinite(r) ? r : 0.f; };
  radii = {sane(radii.tl), sane(radii.tr), sane(radii.br), sane(radii.bl)};
  if (!(rect.width > 0.f) || !(rect.height > 0.f))
    return {};
  return radii.scaled(detail::corner_side_limit(rect, radii, 1.f));
}

// Always 4*(steps+1) points (TR, BR, BL, TL), sharp duplicates kept, so
// inner and outer outlines pair point for point.
inline RoundedOutline rounded_outline(RectangleType rect, CornerShape shape,
                                      int segments) {
  RoundedOutline out;
  out.steps = std::clamp(segments <= 0 ? 8 : segments, 4, 64);
  out.radii = clamp_corner_radii(rect, shape.radii);
  const CornerRadii r = out.radii;

  // One cubic per corner, tangent 1.6r out (Figma's 60% smoothing), reduced
  // globally on a tight side. At 1.0 the control below is the circle-fitting
  // cubic, so a capsule degrades to circular; this isn't G2 or Apple's path.
  const float m = shape.curve == CornerCurve::Continuous
                      ? std::clamp(detail::corner_side_limit(rect, r, 1.6f),
                                   1.f, 1.6f)
                      : 1.f;
  out.extension = m;
  const float control =
      0.447715f + (0.16f - 0.447715f) * ((m - 1.f) / 0.6f);

  struct Corner {
    Vector2Type at, start, end;
    float radius;
  };
  const std::array<Corner, 4> corners{
      Corner{{rect.x + rect.width, rect.y}, {-1, 0}, {0, 1}, r.tr},
      Corner{{rect.x + rect.width, rect.y + rect.height}, {0, -1}, {-1, 0}, r.br},
      Corner{{rect.x, rect.y + rect.height}, {1, 0}, {0, -1}, r.bl},
      Corner{{rect.x, rect.y}, {0, 1}, {1, 0}, r.tl}};
  const auto add = [](Vector2Type p, Vector2Type d, float distance) {
    return Vector2Type{p.x + d.x * distance, p.y + d.y * distance};
  };
  for (const Corner &c : corners) {
    for (int step = 0; step <= out.steps; ++step) {
      const float t = static_cast<float>(step) / static_cast<float>(out.steps);
      Vector2Type point = c.at;
      if (c.radius > 0.f && shape.curve == CornerCurve::Circular) {
        const Vector2Type center =
            add(add(c.at, c.start, c.radius), c.end, c.radius);
        const float angle = t * PI * 0.5f;
        point = {center.x - c.radius * (c.end.x * std::cos(angle) +
                                        c.start.x * std::sin(angle)),
                 center.y - c.radius * (c.end.y * std::cos(angle) +
                                        c.start.y * std::sin(angle))};
      } else if (c.radius > 0.f) {
        const Vector2Type p0 = add(c.at, c.start, m * c.radius);
        const Vector2Type p1 = add(c.at, c.start, control * c.radius);
        const Vector2Type p2 = add(c.at, c.end, control * c.radius);
        const Vector2Type p3 = add(c.at, c.end, m * c.radius);
        const float u = 1.f - t;
        const auto axis = [&](float a, float b, float d, float e) {
          return u * u * u * a + 3.f * u * u * t * b + 3.f * u * t * t * d +
                 t * t * t * e;
        };
        point = {axis(p0.x, p1.x, p2.x, p3.x), axis(p0.y, p1.y, p2.y, p3.y)};
      }
      out.points[out.count++] = point;
    }
  }
  return out;
}

} // namespace afterhours
