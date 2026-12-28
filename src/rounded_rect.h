#pragma once

// The rounded rectangle as geometry, once: its perimeter for a textured
// fill and its interior for a hit test. Fills and borders already walk
// their own copies of these arcs in each backend; a clip that disagreed
// with them by a pixel would show a seam exactly where a person looks, so
// the radius rule and the corner bits are spelled here and shared.
//
// Bits are the library's: 3 top-left, 2 top-right, 1 bottom-left,
// 0 bottom-right. A corner with no bit is square, and the perimeter still
// goes through it.

#include <algorithm>
#include <bitset>
#include <cmath>
#include <vector>

#include "corner_geometry.h"
#include "developer.h"

namespace afterhours::rounded_rect {

inline float clamped_radius(RectangleType rect, float radius) {
  return std::clamp(radius, 0.f,
                    std::min(rect.width, rect.height) * 0.5f);
}

inline float radius_for_roundness(RectangleType rect, float roundness) {
  return clamped_radius(rect, std::min(rect.width, rect.height) * 0.5f *
                                  std::clamp(roundness, 0.f, 1.f));
}

// Clockwise from the top edge, no repeated closing point.
inline std::vector<Vector2Type> perimeter(RectangleType rect, float radius,
                                          std::bitset<4> corners,
                                          int segments = 12) {
  const float r = clamped_radius(rect, radius);
  const int segs = std::max(1, segments);
  const float x = rect.x, y = rect.y, w = rect.width, h = rect.height;
  const float tl = corners.test(3) ? r : 0.f;
  const float tr = corners.test(2) ? r : 0.f;
  const float bl = corners.test(1) ? r : 0.f;
  const float br = corners.test(0) ? r : 0.f;
  constexpr float PI_VALUE = 3.14159265358979323846f;
  std::vector<Vector2Type> points;
  const auto arc = [&](float cx, float cy, float corner_r, float start) {
    if (corner_r <= 0.f) {
      points.push_back({cx, cy});
      return;
    }
    for (int i = 0; i <= segs; ++i) {
      const float a =
          start + PI_VALUE * 0.5f * static_cast<float>(i) / static_cast<float>(segs);
      points.push_back({cx + corner_r * std::cos(a),
                        cy + corner_r * std::sin(a)});
    }
  };
  // A square corner's centre is the corner, so the same call serves both.
  arc(x + tl, y + tl, tl, PI_VALUE);
  arc(x + w - tr, y + tr, tr, -PI_VALUE * 0.5f);
  arc(x + w - br, y + h - br, br, 0.f);
  arc(x + bl, y + h - bl, bl, PI_VALUE * 0.5f);
  return points;
}

inline bool contains(RectangleType rect, float radius, std::bitset<4> corners,
                     float px, float py) {
  if (px < rect.x || py < rect.y || px > rect.x + rect.width ||
      py > rect.y + rect.height)
    return false;
  const float r = clamped_radius(rect, radius);
  if (r <= 0.f)
    return true;
  const auto outside = [&](float cx, float cy) {
    const float dx = px - cx, dy = py - cy;
    return dx * dx + dy * dy > r * r;
  };
  if (corners.test(3) && px < rect.x + r && py < rect.y + r &&
      outside(rect.x + r, rect.y + r))
    return false;
  if (corners.test(2) && px > rect.x + rect.width - r && py < rect.y + r &&
      outside(rect.x + rect.width - r, rect.y + r))
    return false;
  if (corners.test(1) && px < rect.x + r && py > rect.y + rect.height - r &&
      outside(rect.x + r, rect.y + rect.height - r))
    return false;
  if (corners.test(0) && px > rect.x + rect.width - r &&
      py > rect.y + rect.height - r &&
      outside(rect.x + rect.width - r, rect.y + rect.height - r))
    return false;
  return true;
}

// The shared outline, for a widget that named four radii or a curve.
// A clip has to be the shape its fill is, or the seam shows exactly
// where the radii differ.
inline std::vector<Vector2Type> perimeter(RectangleType rect,
                                          CornerShape shape,
                                          int segments = 12) {
  const RoundedOutline outline = rounded_outline(rect, shape, segments);
  std::vector<Vector2Type> points;
  for (size_t i = 0; i < outline.count; ++i)
    if (points.empty() || points.back().x != outline.points[i].x ||
        points.back().y != outline.points[i].y)
      points.push_back(outline.points[i]);
  while (points.size() > 1 && points.back().x == points[0].x &&
         points.back().y == points[0].y)
    points.pop_back();
  return points;
}

inline bool contains(RectangleType rect, CornerShape shape, float px,
                     float py) {
  if (px < rect.x || py < rect.y || px > rect.x + rect.width ||
      py > rect.y + rect.height)
    return false;
  // The outline is convex and the continuous curve has no cheap exact
  // test, so ask the same polygon the paint walked, finer.
  const auto points = perimeter(rect, shape, 32);
  bool inside = false;
  for (size_t i = 0, j = points.size() - 1; i < points.size(); j = i++) {
    const Vector2Type a = points[i], b = points[j];
    if ((a.y > py) != (b.y > py) &&
        px < (b.x - a.x) * (py - a.y) / (b.y - a.y) + a.x)
      inside = !inside;
  }
  return inside;
}

} // namespace afterhours::rounded_rect
