#pragma once

// Four corners and a curve, in one place.
//
// A rounded rect used to have one circular radius and a bitset saying which
// corners got it, and every consumer walked that shape privately: the sokol
// fill, the border ring, the gradient polygon, raylib's custom rectangle.
// So a tab sitting flush against its card had to pick one number for the
// corner that takes the card's 13 and the one that keeps the tab's own 10,
// and no radius at all makes a circle sit where a continuous corner sits.
//
// This is the outline those consumers share. It is geometry only -- no
// backend, no colour -- and the legacy single-radius calls do not go through
// it, so a widget that names no radii and no curve draws exactly the calls
// it drew before, raylib's own rounded rectangle included.

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>

#include "developer.h"

namespace afterhours {

// Pixels, in the order a designer states them.
struct CornerRadii {
  float tl = 0.f, tr = 0.f, br = 0.f, bl = 0.f;

  static constexpr CornerRadii all(float r) { return {r, r, r, r}; }
  bool any() const { return tl > 0.f || tr > 0.f || br > 0.f || bl > 0.f; }
  // The mask every backend reads: 3 top-left, 2 top-right, 1 bottom-left,
  // 0 bottom-right. The struct order, the outline order and raylib's argument
  // order are three more, which is how this area got its history, so every
  // translation lives in this header.
  CornerRadii masked(std::bitset<4> corners) const {
    return {corners.test(3) ? tl : 0.f, corners.test(2) ? tr : 0.f,
            corners.test(0) ? br : 0.f, corners.test(1) ? bl : 0.f};
  }
  // Concentric, for a border's inner edge, a shadow layer and a focus ring.
  // A sharp corner stays sharp: expanding a rect should not round a corner
  // the caller made square.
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

// The CSS border-radius rule: one factor scales all four, so a flush tab in a
// tight pane keeps its 13:10 ratio instead of having one corner capped.
inline CornerRadii clamp_corner_radii(RectangleType rect, CornerRadii radii) {
  const auto sane = [](float r) { return r > 0.f && std::isfinite(r) ? r : 0.f; };
  radii = {sane(radii.tl), sane(radii.tr), sane(radii.br), sane(radii.bl)};
  if (!(rect.width > 0.f) || !(rect.height > 0.f))
    return {};
  float f = 1.f;
  const auto side = [&f](float length, float a, float b) {
    if (a + b > 0.f)
      f = std::min(f, length / (a + b));
  };
  side(rect.width, radii.tl, radii.tr);
  side(rect.height, radii.tr, radii.br);
  side(rect.width, radii.bl, radii.br);
  side(rect.height, radii.tl, radii.bl);
  return radii.scaled(f);
}

// Always 4*(steps+1) points, top-right, bottom-right, bottom-left, top-left,
// duplicates kept for sharp corners. That grouping matches the border ring
// and the gradient polygon, and an inner outline pairs point for point with
// the outer one even when a thickness eats a radius whole.
inline RoundedOutline rounded_outline(RectangleType rect, CornerShape shape,
                                      int segments) {
  RoundedOutline out;
  out.steps = std::clamp(segments <= 0 ? 8 : segments, 4, 64);
  out.radii = clamp_corner_radii(rect, shape.radii);
  const CornerRadii r = out.radii;

  // A continuous corner is one cubic. Its tangent runs 1.6 radii along each
  // edge -- Figma's 60% corner smoothing, the published approximation of the
  // iOS curve -- reduced globally when a side is tight, so adjacent tangent
  // points cannot cross and one tight side does not make the shape lopsided.
  // After the CSS clamp the multiplier lands in [1, 1.6]. The controls sit on
  // the edges: at 1.0 that is the standard circle-fitting cubic, so a
  // continuous capsule degrades into a circular one instead of losing
  // radius, and at 1.6 the diagonal inset is 0.260r against the circle's
  // 0.293r with almost no curvature where the curve leaves the straight edge.
  // That pair is the whole complaint: it starts bending earlier, eases in,
  // and still sits outside the circle at the diagonal. One cubic is not G2
  // and is not Apple's exact path.
  float m = 1.f;
  if (shape.curve == CornerCurve::Continuous) {
    m = 1.6f;
    const auto side = [&m](float length, float a, float b) {
      if (a + b > 0.f)
        m = std::min(m, length / (a + b));
    };
    side(rect.width, r.tl, r.tr);
    side(rect.height, r.tr, r.br);
    side(rect.width, r.bl, r.br);
    side(rect.height, r.tl, r.bl);
    m = std::clamp(m, 1.f, 1.6f);
  }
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
        // The real arc, not a cubic of it: that is what the border and the
        // gradient already walk.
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
