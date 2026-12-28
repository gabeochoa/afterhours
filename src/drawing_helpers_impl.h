#pragma once

// Backend first: tessellation calls primitives.

#include "drawing_helpers.h"

#ifdef AFTER_HOURS_USE_RAYLIB
#include "backends/raylib/drawing_helpers_impl.h"
#elif defined(AFTER_HOURS_SOKOL)
#include "backends/sokol/drawing_helpers_impl.h"
#elif defined(AFTER_HOURS_USE_PSX)
#include "backends/psx/drawing_helpers_impl.h"
#else
#include "backends/none/drawing_helpers_impl.h"
#endif

#include <array>
#include <cmath>
#include <string>

namespace afterhours {

// Bodies more than one backend shares verbatim live here, not in each
// backend object. rect.h already owns overlap/intersection.
AH_DEF void set_blend_mode_separate(const blend::Separate &separate) {
  if (blend::detail::current_mode() == blend::Mode::CustomSeparate &&
      blend::detail::current_separate() == separate)
    return;
  blend::detail::current_separate() = separate;
  blend::detail::current_mode() = blend::Mode::CustomSeparate;
  blend::detail::transition_count()++;
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  apply_blend_separate(separate);
#else
  capture::record("blend_separate", RectangleType{}, ColorType{});
#endif
}

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
AH_DEF void begin_shader_mode(graphics::ShaderType &shader) {
  graphics::begin_shader_mode(shader);
}
AH_DEF void end_shader_mode() { graphics::end_shader_mode(); }

AH_DEF std::vector<uint8_t>
capture_render_texture_to_memory(const graphics::RenderTextureType &rt) {
  auto result = capture_render_texture_png(rt);
  if (!result) return {};
  return std::move(result->bytes);
}
#else
AH_DEF std::vector<uint8_t>
capture_render_texture_to_memory(const graphics::RenderTextureType &) {
  log_error("@notimplemented capture_render_texture_to_memory");
  return {};
}
#endif

#ifndef AFTER_HOURS_USE_RAYLIB
AH_DEF bool check_collision_point_line(Vector2Type point, Vector2Type p1,
                                       Vector2Type p2, float threshold) {
  const float dx = p2.x - p1.x, dy = p2.y - p1.y;
  const float len_sq = dx * dx + dy * dy;
  float t = len_sq > 0.f
                ? ((point.x - p1.x) * dx + (point.y - p1.y) * dy) / len_sq
                : 0.f;
  t = std::clamp(t, 0.f, 1.f);
  const float nx = p1.x + t * dx - point.x;
  const float ny = p1.y + t * dy - point.y;
  // Strict <, as raylib.
  return nx * nx + ny * ny < threshold * threshold;
}
AH_DEF bool check_collision_recs(RectangleType a, RectangleType b) {
  return rect::overlaps(a, b);
}
AH_DEF RectangleType get_collision_rec(RectangleType a, RectangleType b) {
  return rect::overlaps(a, b) ? rect::intersection(a, b)
                               : RectangleType{0, 0, 0, 0};
}

namespace detail {
AH_DEF afterhours::Font &default_font_override() {
  static afterhours::Font font{};
  return font;
}
}

AH_DEF void set_default_font(afterhours::Font font) {
  detail::default_font_override() = font;
}
AH_DEF void clear_default_font() { detail::default_font_override() = {}; }
AH_DEF afterhours::Font get_default_font() {
  return detail::default_font_override();
}
AH_DEF afterhours::Font get_unset_font() { return get_default_font(); }
#endif

#if defined(AFTER_HOURS_USE_NONE) || defined(AFTER_HOURS_USE_PSX)
AH_DEF void draw_rectangle_gradient_ex(const RectangleType, const Color,
                                       const Color, const Color, const Color) {
  log_error("@notimplemented draw_rectangle_gradient_ex");
}
AH_DEF void draw_circle_gradient(int, int, float, Color, Color) {
  log_error("@notimplemented draw_circle_gradient");
}
AH_DEF void draw_texture_npatch(const TextureType,
                                const RectangleType, int, int, int, int,
                                const Color) {
  log_error("@notimplemented draw_texture_npatch");
}
AH_DEF void draw_ring_segment(float, float, float, float, float, float, int,
                              Color) {
  log_error("@notimplemented draw_ring_segment");
}
AH_DEF void draw_ring(float, float, float, float, int, Color) {
  log_error("@notimplemented draw_ring");
}
AH_DEF void set_blend_mode(blend::Mode mode) {
  if (mode == blend::detail::current_mode())
    return;
  blend::detail::current_mode() = mode;
  blend::detail::transition_count()++;
  capture::record("blend", RectangleType{}, ColorType{});
}
AH_DEF void begin_scissor_mode(int, int, int, int) {
  log_error("@notimplemented begin_scissor_mode");
}
AH_DEF void end_scissor_mode() {
  log_error("@notimplemented end_scissor_mode");
}
AH_DEF void push_rotation(float, float, float) {
  log_error("@notimplemented push_rotation");
}
AH_DEF void pop_rotation() { log_error("@notimplemented pop_rotation"); }
AH_DEF void draw_line(int, int, int, int, Color) {
  log_error("@notimplemented draw_line");
}
AH_DEF void draw_line_strip(Vector2Type *, int, Color) {
  log_error("@notimplemented draw_line_strip");
}
AH_DEF void draw_circle(int, int, float, Color) {
  log_error("@notimplemented draw_circle");
}
AH_DEF void draw_circle_v(Vector2Type, float, Color) {
  log_error("@notimplemented draw_circle_v");
}
AH_DEF void draw_circle_lines(int, int, float, Color) {
  log_error("@notimplemented draw_circle_lines");
}
AH_DEF void draw_circle_sector(Vector2Type, float, float, float, int, Color) {
  log_error("@notimplemented draw_circle_sector");
}
AH_DEF void draw_circle_sector_lines(Vector2Type, float, float, float, int,
                                     Color) {
  log_error("@notimplemented draw_circle_sector_lines");
}
AH_DEF void draw_ellipse(int, int, float, float, Color) {
  log_error("@notimplemented draw_ellipse");
}
AH_DEF void draw_ellipse_lines(int, int, float, float, Color) {
  log_error("@notimplemented draw_ellipse_lines");
}
AH_DEF void draw_triangle_lines(Vector2Type a, Vector2Type b, Vector2Type c,
                                Color color) {
  draw_triangle(a, b, c, color);
}
AH_DEF void draw_poly(Vector2Type, int, float, float, Color) {
  log_error("@notimplemented draw_poly");
}
AH_DEF void draw_poly_lines(Vector2Type, int, float, float, Color) {
  log_error("@notimplemented draw_poly_lines");
}
AH_DEF void draw_poly_lines_ex(Vector2Type, int, float, float, float, Color) {
  log_error("@notimplemented draw_poly_lines_ex");
}
AH_DEF void begin_texture_mode(graphics::RenderTextureType &) {
  log_error("@notimplemented begin_texture_mode");
}
AH_DEF void end_texture_mode() {
  log_error("@notimplemented end_texture_mode");
}
AH_DEF void copy_screen_to_render_texture(graphics::RenderTextureType &, RectangleType) {
  log_error("@notimplemented copy_screen_to_render_texture");
}
AH_DEF void draw_render_texture(const graphics::RenderTextureType &, float,
                                float, Color) {
  log_error("@notimplemented draw_render_texture");
}
AH_DEF bool capture_render_texture(const graphics::RenderTextureType &,
                                   const std::filesystem::path &) {
  log_error("@notimplemented capture_render_texture");
  return false;
}
AH_DEF std::vector<uint8_t> capture_screen_to_memory() {
  log_error("@notimplemented capture_screen_to_memory");
  return {};
}
namespace graphics {
AH_DEF void clear_background(Color c) {
  capture::record("clear", RectangleType{0, 0, 0, 0}, c, "");
}
}
#endif


AH_DEF std::vector<GradientStop>
normalized_gradient_stops(std::span<const GradientStop> stops) {
  std::vector<GradientStop> out(stops.begin(), stops.end());
  for (auto &stop : out) {
    if (!(stop.position > 0.f))
      stop.position = 0.f;
    else if (stop.position > 1.f)
      stop.position = 1.f;
  }
  std::stable_sort(out.begin(), out.end(), [](const auto &a, const auto &b) {
    return a.position < b.position;
  });
  if (out.empty())
    return out;
  if (out.front().position > 0.f)
    out.insert(out.begin(), GradientStop{0.f, out.front().color});
  if (out.back().position < 1.f)
    out.push_back(GradientStop{1.f, out.back().color});
  return out;
}

namespace detail {

// Stack; 64 segments/corner max.
struct GradientPolygon {
  std::array<Vector2Type, 4 * 65 + 8> points{};
  size_t count = 0;
  void push(Vector2Type p) {
    if (count > 0 && points[count - 1].x == p.x && points[count - 1].y == p.y)
      return;
    if (count < points.size())
      points[count++] = p;
  }
  void finish() {
    while (count > 1 && points[count - 1].x == points[0].x &&
           points[count - 1].y == points[0].y)
      --count;
  }
};

// Same walk as border: corners agree.
AH_DEF GradientPolygon rounded_gradient_polygon(RectangleType rect,
                                                float roundness, int segments,
                                                std::bitset<4> corners) {
  const float shorter = std::min(rect.width, rect.height);
  const float radius =
      (roundness > 0.f ? std::min(roundness, 1.f) : 0.f) * shorter * 0.5f;
  const int steps = std::clamp(segments <= 0 ? 8 : segments, 4, 64);
  const std::array<int, 4> bits{2, 0, 1, 3}; // TR, BR, BL, TL
  GradientPolygon polygon;
  for (int corner = 0; corner < 4; ++corner) {
    const float r = corners.test(bits[corner]) ? radius : 0.f;
    const bool right = corner < 2;
    const bool bottom = corner == 1 || corner == 2;
    const Vector2Type center{rect.x + (right ? rect.width - r : r),
                             rect.y + (bottom ? rect.height - r : r)};
    const int count = r > 0.f ? steps : 1;
    for (int step = 0; step <= count; ++step) {
      const float angle = (static_cast<float>(corner - 1) +
                           static_cast<float>(step) / count) *
                          PI * 0.5f;
      polygon.push(Vector2Type{center.x + r * std::cos(angle),
                               center.y + r * std::sin(angle)});
    }
  }
  polygon.finish();
  return polygon;
}

// Slab per stop: color affine inside.
AH_DEF GradientPolygon clip_gradient_slab(const GradientPolygon &polygon,
                                          bool horizontal, float lo,
                                          float hi) {
  GradientPolygon current = polygon;
  for (int side = 0; side < 2; ++side) {
    const float bound = side == 0 ? lo : hi;
    const auto axis = [&](Vector2Type p) { return horizontal ? p.x : p.y; };
    const auto inside = [&](Vector2Type p) {
      return side == 0 ? axis(p) >= bound : axis(p) <= bound;
    };
    GradientPolygon next;
    for (size_t i = 0; i < current.count; ++i) {
      const Vector2Type a = current.points[i];
      const Vector2Type b = current.points[(i + 1) % current.count];
      if (inside(a))
        next.push(a);
      if (inside(a) != inside(b)) {
        const float t = (bound - axis(a)) / (axis(b) - axis(a));
        next.push(Vector2Type{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
      }
    }
    next.finish();
    current = next;
    if (current.count == 0)
      break;
  }
  return current;
}

// Stops normalized, covering 0..1.
AH_DEF void draw_rounded_gradient_stops(RectangleType rect, float roundness,
                                        int segments, std::bitset<4> corners,
                                        std::span<const GradientStop> stops,
                                        bool horizontal) {
  if (stops.size() < 2)
    return;
  if (capture::enabled()) {
    std::string detail = ";roundness=" + std::to_string(roundness) +
                         ";corners=" + std::to_string(corners.to_ulong()) +
                         ";segments=" + std::to_string(segments);
    if (stops.size() > 2) {
      detail += ";stops=";
      for (size_t i = 0; i < stops.size(); ++i) {
        const Color c = stops[i].color;
        detail += (i ? "|" : "") + std::to_string(stops[i].position) + ":" +
                  std::to_string(c.r) + "," + std::to_string(c.g) + "," +
                  std::to_string(c.b) + "," + std::to_string(c.a);
      }
    }
    capture::record_gradient(horizontal, rect, stops.front().color,
                             stops.back().color, detail.c_str());
  }
  if (!(rect.width > 0.f) || !(rect.height > 0.f))
    return;
  const GradientPolygon polygon =
      rounded_gradient_polygon(rect, roundness, segments, corners);
  if (polygon.count < 3)
    return;
  const float origin = horizontal ? rect.x : rect.y;
  const float extent = horizontal ? rect.width : rect.height;
  for (size_t i = 0; i + 1 < stops.size(); ++i) {
    const GradientStop &a = stops[i];
    const GradientStop &b = stops[i + 1];
    if (!(b.position > a.position))
      continue; // hard edge: slabs own both sides
    const GradientPolygon slab = clip_gradient_slab(
        polygon, horizontal, origin + extent * a.position,
        origin + extent * b.position);
    if (slab.count < 3)
      continue;
    // Convex slab: fan tiles it.
    std::array<Vector2Type, 3 * 268> points{};
    std::array<Color, 3 * 268> colors{};
    size_t count = 0;
    const auto emit = [&](Vector2Type p) {
      const float t = (horizontal ? p.x : p.y) - origin;
      points[count] = p;
      colors[count] = gradient_lerp(
          a.color, b.color,
          (t / extent - a.position) / (b.position - a.position));
      ++count;
    };
    for (size_t j = 1; j + 1 < slab.count; ++j) {
      emit(slab.points[0]);
      emit(slab.points[j]);
      emit(slab.points[j + 1]);
    }
    draw_vertex_colored_triangles(points.data(), colors.data(), count);
  }
}

}

AH_DEF void draw_rectangle_rounded_gradient(const RectangleType rect,
                                            const float roundness,
                                            const int segments,
                                            const std::bitset<4> corners,
                                            std::span<const GradientStop> stops,
                                            const bool horizontal) {
  const std::vector<GradientStop> normalized = normalized_gradient_stops(stops);
  detail::draw_rounded_gradient_stops(rect, roundness, segments, corners,
                                      normalized, horizontal);
}

AH_DEF void draw_rectangle_rounded_gradient(const RectangleType rect,
                                            const float roundness,
                                            const int segments,
                                            const std::bitset<4> corners,
                                            const Color from, const Color to,
                                            const bool horizontal) {
  const std::array<GradientStop, 2> stops{GradientStop{0.f, from},
                                          GradientStop{1.f, to}};
  detail::draw_rounded_gradient_stops(rect, roundness, segments, corners,
                                      stops, horizontal);
}

AH_DEF void set_blend_factors(int src_factor, int dst_factor, int equation) {
  blend::Separate sep = blend::current_separate();
  sep.src_rgb = blend::factor_from_gl(src_factor);
  sep.dst_rgb = blend::factor_from_gl(dst_factor);
  sep.src_alpha = blend::factor_from_gl(src_factor);
  sep.dst_alpha = blend::factor_from_gl(dst_factor);
  sep.rgb_eq = sep.alpha_eq = static_cast<blend::Equation>(
      equation >= 0 && equation <= 4 ? equation : 0);
  set_blend_mode_separate(sep);
}
AH_DEF void set_blend_factors_separate(int src_rgb, int dst_rgb, int src_alpha,
                                       int dst_alpha, int eq_rgb,
                                       int eq_alpha) {
  blend::Separate sep;
  sep.src_rgb = blend::factor_from_gl(src_rgb);
  sep.dst_rgb = blend::factor_from_gl(dst_rgb);
  sep.src_alpha = blend::factor_from_gl(src_alpha);
  sep.dst_alpha = blend::factor_from_gl(dst_alpha);
  sep.rgb_eq = static_cast<blend::Equation>(
      eq_rgb >= 0 && eq_rgb <= 4 ? eq_rgb : 0);
  sep.alpha_eq = static_cast<blend::Equation>(
      eq_alpha >= 0 && eq_alpha <= 4 ? eq_alpha : 0);
  set_blend_mode_separate(sep);
}


AH_DEF void draw_triangle_strip(const Vector2Type *points,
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

AH_DEF void draw_triangle_fan(const Vector2Type *points,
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
AH_DEF void spline_record_bounds(const Vector2Type *points,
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

// Joint discs stop bend gaps.
template <typename Sample>
void draw_spline_sampled(Sample sample, const float thickness,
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
}

AH_DEF void draw_spline_linear(const Vector2Type *points,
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

AH_DEF void draw_spline_segment_bezier_quadratic(const Vector2Type p1,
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

AH_DEF void draw_spline_segment_bezier_cubic(const Vector2Type p1,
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

AH_DEF void draw_spline_segment_basis(const Vector2Type p1,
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

AH_DEF void draw_spline_segment_catmull_rom(const Vector2Type p1,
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

}
