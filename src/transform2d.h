#pragma once

// One 2D transform, as a 3x3 matrix over homogeneous coordinates.
//
// The UI used to carry scale in a rect, rotation in a separate float and
// translation in the rect again, which only composes while every step is
// axis-aligned: a scaled parent moved a child's box but not its glyphs,
// borders or custom draws, and there was nowhere for skew or perspective to
// go at all. A homography holds all of them, so render, hit-testing and
// bounds can ask one object the same question.
//
// Rows are m[0..2], m[3..5], m[6..8]. `a * b` applies b first, then a.
// map() divides by w, so a projective transform maps points the way the
// GPU will; bounds() is the axis-aligned box round the mapped corners,
// which is exact while no edge crosses the eye plane (w keeps its sign).

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

#include "developer.h"

namespace afterhours {

struct Transform2D {
  std::array<float, 9> m{1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};

  static Transform2D identity() { return {}; }
  static Transform2D translation(float x, float y) {
    Transform2D t;
    t.m[2] = x;
    t.m[5] = y;
    return t;
  }
  static Transform2D scaling(float x, float y) {
    Transform2D t;
    t.m[0] = x;
    t.m[4] = y;
    return t;
  }
  static Transform2D rotation_deg(float deg) {
    const float rad = deg * 3.14159265358979323846f / 180.f;
    const float c = std::cos(rad), s = std::sin(rad);
    Transform2D t;
    t.m[0] = c;
    t.m[1] = -s;
    t.m[3] = s;
    t.m[4] = c;
    return t;
  }
  // CSS skewX/skewY, in degrees: x grows with y, y grows with x.
  static Transform2D skew_deg(float x, float y) {
    const float k = 3.14159265358979323846f / 180.f;
    Transform2D t;
    t.m[1] = std::tan(x * k);
    t.m[3] = std::tan(y * k);
    return t;
  }
  // A plane turned about the vertical then the horizontal axis, seen
  // from `distance` pixels away. Distance 0 is the orthographic tilt,
  // which foreshortens without any convergence -- a card flip wants a
  // distance, a subtle lean often doesn't.
  //
  // Signs match CSS: a positive rotate_y sends the right edge away, a
  // positive rotate_x sends the top away. There's no backface culling,
  // so past 90 degrees you see the widget mirrored, which is what a
  // flip animation crossing the middle needs you to be able to decide
  // about yourself.
  static Transform2D perspective_deg(float rotate_x, float rotate_y,
                                     float distance) {
    const float k = 3.14159265358979323846f / 180.f;
    const float ca = std::cos(rotate_x * k), sa = std::sin(rotate_x * k);
    const float cb = std::cos(rotate_y * k), sb = std::sin(rotate_y * k);
    Transform2D t;
    t.m[0] = cb;
    t.m[3] = sb * sa;
    t.m[4] = ca;
    if (distance > 0.f) {
      t.m[6] = sb * ca / distance;
      t.m[7] = -sa / distance;
    }
    return t;
  }
  // The same transform, with `pivot` held still instead of the origin.
  static Transform2D about(Vector2Type pivot, const Transform2D &t) {
    return translation(pivot.x, pivot.y) * t *
           translation(-pivot.x, -pivot.y);
  }

  Transform2D operator*(const Transform2D &o) const {
    Transform2D r;
    for (int row = 0; row < 3; ++row)
      for (int col = 0; col < 3; ++col) {
        float v = 0.f;
        for (int k = 0; k < 3; ++k)
          v += m[row * 3 + k] * o.m[k * 3 + col];
        r.m[row * 3 + col] = v;
      }
    return r;
  }

  [[nodiscard]] bool is_affine() const {
    return std::abs(m[6]) < 1e-9f && std::abs(m[7]) < 1e-9f;
  }
  [[nodiscard]] bool is_identity() const { return m == Transform2D{}.m; }
  // A scissor says this exactly; skew, matrix rotation and perspective
  // need a detour shape.
  [[nodiscard]] bool is_axis_aligned() const {
    return std::abs(m[1]) < 1e-9f && std::abs(m[3]) < 1e-9f && is_affine();
  }

  // A point on the eye plane has no screen position. Callers that must
  // answer anyway (bounds, capture) get the unmapped point from map(),
  // and callers that can refuse (hit-testing) use try_map().
  [[nodiscard]] std::optional<Vector2Type> try_map(Vector2Type p) const {
    const float w = m[6] * p.x + m[7] * p.y + m[8];
    if (!std::isfinite(w) || std::abs(w) < 1e-9f)
      return std::nullopt;
    return Vector2Type{(m[0] * p.x + m[1] * p.y + m[2]) / w,
                       (m[3] * p.x + m[4] * p.y + m[5]) / w};
  }
  [[nodiscard]] Vector2Type map(Vector2Type p) const {
    return try_map(p).value_or(p);
  }
  [[nodiscard]] std::array<Vector2Type, 4> corners(RectangleType r) const {
    return {map({r.x, r.y}), map({r.x + r.width, r.y}),
            map({r.x + r.width, r.y + r.height}), map({r.x, r.y + r.height})};
  }
  [[nodiscard]] RectangleType bounds(RectangleType r) const {
    const auto c = corners(r);
    float x0 = c[0].x, x1 = c[0].x, y0 = c[0].y, y1 = c[0].y;
    for (const auto p : c) {
      x0 = std::min(x0, p.x);
      x1 = std::max(x1, p.x);
      y0 = std::min(y0, p.y);
      y1 = std::max(y1, p.y);
    }
    return {x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0)};
  }
  [[nodiscard]] std::optional<Transform2D> inverse() const {
    const auto &a = m;
    const float det =
        a[0] * (a[4] * a[8] - a[5] * a[7]) - a[1] * (a[3] * a[8] - a[5] * a[6]) +
        a[2] * (a[3] * a[7] - a[4] * a[6]);
    if (!std::isfinite(det) || std::abs(det) < 1e-12f)
      return std::nullopt;
    Transform2D r;
    r.m = {(a[4] * a[8] - a[5] * a[7]) / det,
           (a[2] * a[7] - a[1] * a[8]) / det,
           (a[1] * a[5] - a[2] * a[4]) / det,
           (a[5] * a[6] - a[3] * a[8]) / det,
           (a[0] * a[8] - a[2] * a[6]) / det,
           (a[2] * a[3] - a[0] * a[5]) / det,
           (a[3] * a[7] - a[4] * a[6]) / det,
           (a[1] * a[6] - a[0] * a[7]) / det,
           (a[0] * a[4] - a[1] * a[3]) / det};
    return r;
  }

  // The 4x4 a backend multiplies into its modelview or hands a shader.
  // The z row is zero on purpose: a projected vertex that kept z=0 in
  // clip space after the ortho would land outside the depth range on
  // whichever side of the panel came toward the eye, and half the widget
  // would clip away. Zeroing z makes the ortho produce a constant depth
  // once w divides.
  [[nodiscard]] MatrixType to_matrix() const {
    MatrixType r{};
    r.m0 = m[0];
    r.m1 = m[3];
    r.m3 = m[6];
    r.m4 = m[1];
    r.m5 = m[4];
    r.m7 = m[7];
    r.m12 = m[2];
    r.m13 = m[5];
    r.m15 = m[8];
    return r;
  }
};

// A rectangle the draw is masked to, in the same layout space the draw
// uses, with an optional soft edge measured inward from that rectangle.
// Feather inside rather than either side, because a clip that leaked
// half its feather outside the box it was asked for would be wrong in
// the one way that matters for a reveal.
struct ClipMask {
  RectangleType rect{};
  float feather = 0.f;
};

// What push_transform() has stacked, composed. Capture reads it so a
// recorded draw says where the draw went rather than where layout put it,
// and a custom-draw callback reads it to map its own points to screen.
// Backends own the GPU half; this is the half they all share.
namespace detail_transform {
inline std::vector<Transform2D> &stack() {
  static std::vector<Transform2D> s;
  return s;
}
inline void push(const Transform2D &t) {
  stack().push_back(stack().empty() ? t : stack().back() * t);
}
inline void pop() {
  if (!stack().empty())
    stack().pop_back();
}
} // namespace detail_transform

inline Transform2D active_transform() {
  const auto &s = detail_transform::stack();
  return s.empty() ? Transform2D{} : s.back();
}

} // namespace afterhours
