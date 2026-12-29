#pragma once

#include "../../drawing_helpers.h"
#include "../polyline.h"
#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <span>
#include <vector>

namespace afterhours::ui {

enum class BorderEdge { Top, Right, Bottom, Left, All };

// One station of the border ring: the outer point on the rect and the inner
// point a thickness in from it. The solid border joins consecutive stations
// with two triangles; a dashed one clips that same strip by arc length, so
// a dash is the border the widget would have drawn, with pieces missing --
// not a centreline stroke, which spills half its thickness outside the rect,
// leaves wedge gaps on the outside of every arc vertex, and stops mitering
// square corners.
struct BorderStation {
  Vector2Type outer;
  Vector2Type inner;
  int corner = 0; // 0 top-right, 1 bottom-right, 2 bottom-left, 3 top-left
  int step = 0;
};

inline std::vector<BorderStation>
border_stations(RectangleType rect, float roundness, int segments,
                std::bitset<4> corners, float thickness,
                BorderEdge edge = BorderEdge::All) {
  std::vector<BorderStation> stations;
  const float shorter = std::min(rect.width, rect.height);
  if (shorter <= 0.f || thickness <= 0.f)
    return stations;
  const float width = std::min(thickness, shorter * .5f);
  const float radius = std::clamp(roundness, 0.f, 1.f) * shorter * .5f;
  const int steps = std::max(4, segments);
  const std::array<int, 4> bits{2, 0, 1, 3};
  for (int corner = 0; corner < 4; ++corner) {
    const float r = corners.test(bits[corner]) ? radius : 0.f;
    const float inner_radius = std::max(0.f, r - width);
    const bool right = corner < 2;
    const bool bottom = corner == 1 || corner == 2;
    const Vector2Type center{rect.x + (right ? rect.width - r : r),
                             rect.y + (bottom ? rect.height - r : r)};
    Vector2Type inner_center{
        rect.x + (right ? rect.width - width - inner_radius : width + inner_radius),
        rect.y + (bottom ? rect.height - width - inner_radius : width + inner_radius)};
    // A lone stroke owns the full arc at either end. At a square end,
    // extend it to the edge instead of leaving half of a miter unpainted.
    if (r == 0.f && edge != BorderEdge::All) {
      if (edge == BorderEdge::Top || edge == BorderEdge::Bottom) inner_center.x = center.x;
      else inner_center.y = center.y;
    }
    const int count = r > 0.f ? steps : 1;
    for (int step = 0; step <= count; ++step) {
      const float angle = (static_cast<float>(corner - 1) +
                           static_cast<float>(step) / count) * PI * 0.5f;
      const float x = std::cos(angle), y = std::sin(angle);
      stations.push_back(BorderStation{
          Vector2Type{center.x + r * x, center.y + r * y},
          Vector2Type{inner_center.x + inner_radius * x,
                      inner_center.y + inner_radius * y},
          corner, step});
    }
  }
  return stations;
}

namespace border_detail {
inline void join(Vector2Type previous_outer, Vector2Type previous_inner,
                 Vector2Type outer, Vector2Type inner, Color color) {
  draw_triangle(previous_outer, previous_inner, outer, color);
  draw_triangle(outer, previous_inner, inner, color);
}
} // namespace border_detail

// The same ring for four radii and a curve: the shared outline, an inner one
// a thickness in with concentric radii, and the ownership rules above. A
// true offset of a cubic is not a cubic in this family, and chasing one buys
// sub-pixel accuracy at real complexity cost.
inline void draw_uniform_border(RectangleType rect, CornerShape shape,
                                int segments, float thickness, Color color,
                                BorderEdge edge = BorderEdge::All) {
  if (std::min(rect.width, rect.height) <= 0.f || thickness <= 0.f ||
      color.a == 0)
    return;
  ::afterhours::detail::for_each_rounded_ring_triangle(
      rounded_outline(rect, shape, segments),
      ::afterhours::detail::inner_outline(rect, shape, segments, thickness,
                            static_cast<int>(edge)),
      static_cast<int>(edge),
      [&](Vector2Type a, Vector2Type b, Vector2Type c) {
        draw_triangle(a, b, c, color);
      });
}

inline void draw_uniform_border(RectangleType rect, float roundness, int segments,
                                std::bitset<4> corners, float thickness, Color color,
                                BorderEdge edge = BorderEdge::All) {
  if (color.a == 0)
    return;
  const std::vector<BorderStation> stations =
      border_stations(rect, roundness, segments, corners, thickness, edge);
  if (stations.empty())
    return;
  const auto draws = [edge](int side) {
    return edge == BorderEdge::All || static_cast<int>(edge) == side;
  };
  for (size_t i = 1; i < stations.size(); ++i) {
    const BorderStation &s = stations[i];
    if (draws(s.corner) || (s.step > 0 && draws((s.corner + 1) % 4)))
      border_detail::join(stations[i - 1].outer, stations[i - 1].inner,
                          s.outer, s.inner, color);
  }
  if (draws(0))
    border_detail::join(stations.back().outer, stations.back().inner,
                        stations.front().outer, stations.front().inner, color);
}

// The quads an on/off pattern inks around the whole ring, as
// {outer, inner, inner, outer}. Length runs along the ring's centreline,
// which is where SVG and CSS measure a stroke, from the top-left tangent
// and clockwise -- a [3,3] bubble is only reproducible if the origin is the
// one a designer expects, and the station list starts at the top-right
// because that is where the corner loop happens to begin.
namespace border_detail {
template <typename Fn>
void for_each_dashed_quad(std::vector<BorderStation> stations,
                          std::span<const float> pattern, Fn &&fn) {
  if (stations.size() < 2)
    return;
  // The last station is the top-left tangent, where the top edge begins.
  std::rotate(stations.begin(), stations.end() - 1, stations.end());
  stations.push_back(stations.front());

  const auto centre = [](const BorderStation &s) {
    return Vector2Type{(s.outer.x + s.inner.x) * 0.5f,
                       (s.outer.y + s.inner.y) * 0.5f};
  };
  std::vector<double> at(stations.size(), 0.0);
  for (size_t i = 1; i < stations.size(); ++i) {
    const Vector2Type a = centre(stations[i - 1]), b = centre(stations[i]);
    at[i] = at[i - 1] + std::hypot(static_cast<double>(b.x) - a.x,
                                   static_cast<double>(b.y) - a.y);
  }
  if (!(at.back() > 0.0))
    return;
  const auto station_at = [&](size_t segment, double distance) {
    const double span = at[segment + 1] - at[segment];
    const double f = span > 0.0 ? (distance - at[segment]) / span : 0.0;
    const auto lerp = [f](Vector2Type a, Vector2Type b) {
      return Vector2Type{static_cast<float>(a.x + (b.x - a.x) * f),
                         static_cast<float>(a.y + (b.y - a.y) * f)};
    };
    return BorderStation{lerp(stations[segment].outer,
                              stations[segment + 1].outer),
                         lerp(stations[segment].inner,
                              stations[segment + 1].inner)};
  };
  polyline::for_each_pattern_run(at.back(), pattern, [&](double from,
                                                          double to) {
    for (size_t i = 0; i + 1 < stations.size(); ++i) {
      const double begin = std::max(from, at[i]);
      const double end = std::min(to, at[i + 1]);
      if (!(end > begin))
        continue;
      const BorderStation a = station_at(i, begin);
      const BorderStation b = station_at(i, end);
      fn(std::array<Vector2Type, 4>{a.outer, a.inner, b.inner, b.outer});
    }
  });
}
} // namespace border_detail

template <typename Fn>
void for_each_dashed_border_quad(RectangleType rect, float roundness,
                                 int segments, std::bitset<4> corners,
                                 float thickness,
                                 std::span<const float> pattern, Fn &&fn) {
  border_detail::for_each_dashed_quad(
      border_stations(rect, roundness, segments, corners, thickness),
      pattern, std::forward<Fn>(fn));
}

template <typename Fn>
void for_each_dashed_border_quad(RectangleType rect, CornerShape shape,
                                 int segments, float thickness,
                                 std::span<const float> pattern, Fn &&fn) {
  const RoundedOutline outer = rounded_outline(rect, shape, segments);
  const RoundedOutline inner =
      ::afterhours::detail::inner_outline(rect, shape, segments, thickness);
  std::vector<BorderStation> stations;
  if (outer.count == inner.count)
    for (size_t i = 0; i < outer.count; ++i)
      stations.push_back({outer.points[i], inner.points[i]});
  border_detail::for_each_dashed_quad(std::move(stations), pattern,
                                      std::forward<Fn>(fn));
}

inline void draw_dashed_border(RectangleType rect, CornerShape shape,
                               int segments, float thickness, Color color,
                               std::span<const float> pattern) {
  if (color.a == 0)
    return;
  for_each_dashed_border_quad(
      rect, shape, segments, thickness, pattern,
      [&](const std::array<Vector2Type, 4> &q) {
        border_detail::join(q[0], q[1], q[3], q[2], color);
      });
}

inline void draw_dashed_border(RectangleType rect, float roundness,
                               int segments, std::bitset<4> corners,
                               float thickness, Color color,
                               std::span<const float> pattern) {
  if (color.a == 0)
    return;
  for_each_dashed_border_quad(
      rect, roundness, segments, corners, thickness, pattern,
      [&](const std::array<Vector2Type, 4> &q) {
        border_detail::join(q[0], q[1], q[3], q[2], color);
      });
}

} // namespace afterhours::ui
