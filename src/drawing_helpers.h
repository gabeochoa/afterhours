
#pragma once

#include <algorithm>
#include <bitset>

#include "config.h"

// Rect geometry lives beside the draw calls that consume it.
#include "rect.h"

#ifdef AFTER_HOURS_USE_RAYLIB
#include "backends/raylib/drawing_helpers.h"
#elif defined(AFTER_HOURS_SOKOL)
#include "backends/sokol/drawing_helpers.h"
#elif defined(AFTER_HOURS_USE_PSX)
#define AFTER_HOURS_BACKEND_PSX
#include "backends/psx/drawing_helpers.h"
#else
// The `none` backend records draw calls rather than issuing them (see its
// drawing_helpers.h). Callers that want to assert on what was drawn -- tests,
// mostly -- can key off this instead of re-deriving the backend condition.
#define AFTER_HOURS_BACKEND_NONE
#include "backends/none/drawing_helpers.h"
#endif

namespace afterhours {

// Text layout for raw (non-UI) drawing. Anchors: centered takes the text
// centre, right-aligned takes the text's right edge, with_shadow takes the
// text's top-left and draws the shadow first. For centred + shadow,
// measure with measure_text and offset the with_shadow call by half the
// width. Spacing matches draw_text_ex.
inline void draw_text_centered(const Font font, const char *text,
                               const float center_x, const float y,
                               const float size, const Color color,
                               const float spacing = 1.f) {
  if (!text)
    return;
  const float w = measure_text(font, text, size, spacing).x;
  draw_text_ex(font, text, Vector2Type{center_x - w * 0.5f, y}, size, spacing,
               color);
}

inline void draw_text_right_aligned(const Font font, const char *text,
                                    const float right_x, const float y,
                                    const float size, const Color color,
                                    const float spacing = 1.f) {
  if (!text)
    return;
  const float w = measure_text(font, text, size, spacing).x;
  draw_text_ex(font, text, Vector2Type{right_x - w, y}, size, spacing, color);
}

inline void draw_text_with_shadow(const Font font, const char *text,
                                  const float x, const float y,
                                  const float size, const Color color,
                                  const Color shadow_color,
                                  const float shadow_offset_x = 2.f,
                                  const float shadow_offset_y = 2.f,
                                  const float spacing = 1.f) {
  if (!text)
    return;
  draw_text_ex(font, text,
               Vector2Type{x + shadow_offset_x, y + shadow_offset_y}, size,
               spacing, shadow_color);
  draw_text_ex(font, text, Vector2Type{x, y}, size, spacing, color);
}

// Rounded rects sized in pixels, not in `with_roundness` fractions of the
// short side: the same `px` radius on a row and on a panel. `roundness` in
// the backend calls is a fraction of half the short side, and the default
// corner mask is empty (a square fill that silently discards the radius),
// so these convert and always pass the all-corners mask.
inline float roundness_for_px(const RectangleType rect, const float px) {
  const float s = std::min(rect.width, rect.height);
  return s <= 0.f ? 0.f : std::min(0.5f, px * 2.f / s);
}

inline void draw_rectangle_rounded_px(const RectangleType rect,
                                        const float px, const Color color,
                                        const int segments = 8) {
  draw_rectangle_rounded(rect, roundness_for_px(rect, px), segments, color,
                         std::bitset<4>().set());
}

inline void draw_rectangle_rounded_lines_px(const RectangleType rect,
                                              const float px,
                                              const float thickness,
                                              const Color color,
                                              const int segments = 8) {
  draw_rectangle_rounded_lines_ex(rect, roundness_for_px(rect, px), segments,
                                  thickness, color);
}

// ---------------------------------------------------------------------------
// Raw-draw API (non-UI): the backend drawing_helpers.h included above
// provides the primitives (draw_line_ex, draw_circle_v, draw_triangle,
// draw_poly, draw_texture_pro, draw_text_ex, ...); the functions below
// compose the raylib-shaped variants consumers kept reaching for directly.
// All of them record through capture::record like their siblings, so
// expect_drawn sees them on every backend. Angles are degrees, clockwise
// in screen space, matching raylib.
// ---------------------------------------------------------------------------

inline void draw_rectangle_rec(const RectangleType rect, const Color color) {
  draw_rectangle(rect, color);
}

inline void draw_rectangle_v(const Vector2Type position,
                             const Vector2Type size, const Color color) {
  draw_rectangle(RectangleType{position.x, position.y, size.x, size.y}, color);
}

// 1px outline. draw_rectangle_outline defaults to 3px; lines is the 1px form.
inline void draw_rectangle_lines(const RectangleType rect,
                                 const Color color) {
  draw_rectangle_outline(rect, color, 1.0f);
}

inline void draw_rectangle_lines_ex(const RectangleType rect,
                                    const float thickness,
                                    const Color color) {
  draw_rectangle_outline(rect, color, thickness);
}

inline void draw_triangle_strip(const Vector2Type *points,
                                const int point_count, const Color color) {
  if (!points || point_count < 3)
    return;
  float min_x = points[0].x, min_y = points[0].y, max_x = points[0].x,
        max_y = points[0].y;
  for (int i = 1; i < point_count; i++) {
    min_x = std::min(min_x, points[i].x);
    min_y = std::min(min_y, points[i].y);
    max_x = std::max(max_x, points[i].x);
    max_y = std::max(max_y, points[i].y);
  }
  capture::record("triangle_strip",
                  RectangleType{min_x, min_y, max_x - min_x, max_y - min_y},
                  color, "");
  for (int i = 2; i < point_count; i++)
    draw_triangle(points[i - 2], points[i - 1], points[i], color);
}

inline void draw_triangle_fan(const Vector2Type *points,
                              const int point_count, const Color color) {
  if (!points || point_count < 3)
    return;
  float min_x = points[0].x, min_y = points[0].y, max_x = points[0].x,
        max_y = points[0].y;
  for (int i = 1; i < point_count; i++) {
    min_x = std::min(min_x, points[i].x);
    min_y = std::min(min_y, points[i].y);
    max_x = std::max(max_x, points[i].x);
    max_y = std::max(max_y, points[i].y);
  }
  capture::record("triangle_fan",
                  RectangleType{min_x, min_y, max_x - min_x, max_y - min_y},
                  color, "");
  for (int i = 2; i < point_count; i++)
    draw_triangle(points[0], points[i - 1], points[i], color);
}

namespace detail {
inline void spline_record_bounds(const Vector2Type *points,
                                 const int point_count, const Color color) {
  float min_x = points[0].x, min_y = points[0].y, max_x = points[0].x,
        max_y = points[0].y;
  for (int i = 1; i < point_count; i++) {
    min_x = std::min(min_x, points[i].x);
    min_y = std::min(min_y, points[i].y);
    max_x = std::max(max_x, points[i].x);
    max_y = std::max(max_y, points[i].y);
  }
  capture::record("spline",
                  RectangleType{min_x, min_y, max_x - min_x, max_y - min_y},
                  color, "");
}

// Sample a curve segment into thick line pieces; joints get a disc so
// thick segments do not gap at bends (raylib splines join the same way).
template <typename Sample>
inline void draw_spline_sampled(Sample sample, const float thickness,
                                const Color color) {
  constexpr int STEPS = 16;
  Vector2Type prev = sample(0.f);
  for (int i = 1; i <= STEPS; i++) {
    const Vector2Type cur = sample(static_cast<float>(i) / STEPS);
    draw_line_ex(prev, cur, thickness, color);
    if (i < STEPS && thickness > 1.f)
      draw_circle_v(cur, thickness * 0.5f, color);
    prev = cur;
  }
}
} // namespace detail

inline void draw_spline_segment_linear(const Vector2Type p1,
                                       const Vector2Type p2,
                                       const float thickness,
                                       const Color color) {
  draw_line_ex(p1, p2, thickness, color);
}

inline void draw_spline_linear(const Vector2Type *points,
                               const int point_count, const float thickness,
                               const Color color) {
  if (!points || point_count < 2)
    return;
  detail::spline_record_bounds(points, point_count, color);
  for (int i = 1; i < point_count; i++) {
    draw_line_ex(points[i - 1], points[i], thickness, color);
    if (i < point_count - 1 && thickness > 1.f)
      draw_circle_v(points[i], thickness * 0.5f, color);
  }
}

inline void draw_spline_segment_bezier_quadratic(const Vector2Type p1,
                                                 const Vector2Type c2,
                                                 const Vector2Type p3,
                                                 const float thickness,
                                                 const Color color) {
  const Vector2Type pts[3] = {p1, c2, p3};
  detail::spline_record_bounds(pts, 3, color);
  detail::draw_spline_sampled(
      [&](float t) {
        const float u = 1.f - t;
        return Vector2Type{u * u * p1.x + 2 * u * t * c2.x + t * t * p3.x,
                           u * u * p1.y + 2 * u * t * c2.y + t * t * p3.y};
      },
      thickness, color);
}

inline void draw_spline_segment_bezier_cubic(const Vector2Type p1,
                                             const Vector2Type c2,
                                             const Vector2Type c3,
                                             const Vector2Type p4,
                                             const float thickness,
                                             const Color color) {
  const Vector2Type pts[4] = {p1, c2, c3, p4};
  detail::spline_record_bounds(pts, 4, color);
  detail::draw_spline_sampled(
      [&](float t) {
        const float u = 1.f - t;
        return Vector2Type{
            u * u * u * p1.x + 3 * u * u * t * c2.x + 3 * u * t * t * c3.x +
                t * t * t * p4.x,
            u * u * u * p1.y + 3 * u * u * t * c2.y + 3 * u * t * t * c3.y +
                t * t * t * p4.y};
      },
      thickness, color);
}

inline void draw_spline_segment_basis(const Vector2Type p1,
                                      const Vector2Type p2,
                                      const Vector2Type p3,
                                      const Vector2Type p4,
                                      const float thickness,
                                      const Color color) {
  const Vector2Type pts[4] = {p1, p2, p3, p4};
  detail::spline_record_bounds(pts, 4, color);
  detail::draw_spline_sampled(
      [&](float t) {
        const float t2 = t * t, t3 = t2 * t;
        const float b0 = (1 - t) * (1 - t) * (1 - t) / 6.f;
        const float b1 = (3 * t3 - 6 * t2 + 4) / 6.f;
        const float b2 = (-3 * t3 + 3 * t2 + 3 * t + 1) / 6.f;
        const float b3 = t3 / 6.f;
        return Vector2Type{b0 * p1.x + b1 * p2.x + b2 * p3.x + b3 * p4.x,
                           b0 * p1.y + b1 * p2.y + b2 * p3.y + b3 * p4.y};
      },
      thickness, color);
}

inline void draw_spline_segment_catmull_rom(const Vector2Type p1,
                                            const Vector2Type p2,
                                            const Vector2Type p3,
                                            const Vector2Type p4,
                                            const float thickness,
                                            const Color color) {
  const Vector2Type pts[4] = {p1, p2, p3, p4};
  detail::spline_record_bounds(pts, 4, color);
  detail::draw_spline_sampled(
      [&](float t) {
        const float t2 = t * t, t3 = t2 * t;
        return Vector2Type{
            0.5f * ((2 * p2.x) + (-p1.x + p3.x) * t +
                    (2 * p1.x - 5 * p2.x + 4 * p3.x - p4.x) * t2 +
                    (-p1.x + 3 * p2.x - 3 * p3.x + p4.x) * t3),
            0.5f * ((2 * p2.y) + (-p1.y + p3.y) * t +
                    (2 * p1.y - 5 * p2.y + 4 * p3.y - p4.y) * t2 +
                    (-p1.y + 3 * p2.y - 3 * p3.y + p4.y) * t3)};
      },
      thickness, color);
}

inline void draw_texture(const TextureType tex, const float x, const float y,
                         const Color tint) {
  draw_texture_rec(tex,
                   RectangleType{0.f, 0.f, float(tex.width), float(tex.height)},
                   Vector2Type{x, y}, tint);
}

inline void draw_texture_ex(const TextureType tex,
                            const Vector2Type position, const float rotation,
                            const float scale, const Color tint) {
  draw_texture_pro(tex,
                   RectangleType{0.f, 0.f, float(tex.width), float(tex.height)},
                   RectangleType{position.x, position.y,
                                 float(tex.width) * scale,
                                 float(tex.height) * scale},
                   Vector2Type{0.f, 0.f}, rotation, tint);
}

// RAII scissor: begins on construction, ends on destruction. Nesting
// replaces rather than intersects, matching begin_scissor_mode.
struct ScopedScissor {
  ScopedScissor(const int x, const int y, const int width, const int height) {
    begin_scissor_mode(x, y, width, height);
  }
  ~ScopedScissor() { end_scissor_mode(); }
  ScopedScissor(const ScopedScissor &) = delete;
  ScopedScissor &operator=(const ScopedScissor &) = delete;
};

} // namespace afterhours
