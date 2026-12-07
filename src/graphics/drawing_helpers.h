
#pragma once

#include <algorithm>
#include <bitset>
#include <optional>
#include <span>

#include "../config.h"

// Rect geometry lives beside the draw calls that consume it.
#include "../rect.h"

#ifdef AFTER_HOURS_USE_RAYLIB
#include "../backends/raylib/drawing_helpers.h"
#elif defined(AFTER_HOURS_SOKOL)
#include "../backends/sokol/drawing_helpers.h"
#elif defined(AFTER_HOURS_USE_PSX)
#define AFTER_HOURS_BACKEND_PSX
#include "../backends/psx/drawing_helpers.h"
#else
// The `none` backend records draw calls rather than issuing them (see its
// drawing_helpers.h). Callers that want to assert on what was drawn -- tests,
// mostly -- can key off this instead of re-deriving the backend condition.
#define AFTER_HOURS_BACKEND_NONE
#include "../backends/none/drawing_helpers.h"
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

// Color with alpha scaled by `alpha` (0..1), raylib Fade semantics.
// raylib rlSetBlendMode(int) / rlSetBlendFactors equivalents.
inline void set_blend_mode(int mode) {
  set_blend_mode(blend::mode_from_int(mode));
}
inline void set_blend_factors(int src_factor, int dst_factor, int equation) {
  blend::Separate sep = blend::current_separate();
  sep.src_rgb = blend::factor_from_gl(src_factor);
  sep.dst_rgb = blend::factor_from_gl(dst_factor);
  sep.src_alpha = blend::factor_from_gl(src_factor);
  sep.dst_alpha = blend::factor_from_gl(dst_factor);
  sep.rgb_eq = sep.alpha_eq = static_cast<blend::Equation>(
      equation >= 0 && equation <= 4 ? equation : 0);
  set_blend_mode_separate(sep);
}
inline void set_blend_factors_separate(int src_rgb, int dst_rgb, int src_alpha,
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

inline Color fade(Color color, float alpha) {
  color.a = static_cast<unsigned char>(
      std::clamp(alpha, 0.f, 1.f) * 255.f);
  return color;
}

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

// Collision queries (pure math, one implementation for every backend).
// Edge semantics match raylib: point-in-rect is half-open
// [x, x+width) x [y, y+height); circle tests are inclusive.

inline bool check_collision_point_rec(const Vector2Type point,
                                      const RectangleType rect) {
  return point.x >= rect.x && point.x < rect.x + rect.width &&
         point.y >= rect.y && point.y < rect.y + rect.height;
}

inline bool check_collision_point_circle(const Vector2Type point,
                                         const Vector2Type center,
                                         const float radius) {
  const float dx = point.x - center.x, dy = point.y - center.y;
  return dx * dx + dy * dy <= radius * radius;
}

inline bool check_collision_circles(const Vector2Type center1,
                                    const float radius1,
                                    const Vector2Type center2,
                                    const float radius2) {
  const float dx = center1.x - center2.x, dy = center1.y - center2.y;
  const float r = radius1 + radius2;
  return dx * dx + dy * dy <= r * r;
}

inline bool check_collision_circle_rec(const Vector2Type center,
                                       const float radius,
                                       const RectangleType rect) {
  const float nx = std::clamp(center.x, rect.x, rect.x + rect.width);
  const float ny = std::clamp(center.y, rect.y, rect.y + rect.height);
  const float dx = center.x - nx, dy = center.y - ny;
  return dx * dx + dy * dy <= radius * radius;
}

inline bool check_collision_circle_line(const Vector2Type center,
                                        const float radius,
                                        const Vector2Type p1,
                                        const Vector2Type p2) {
  const float dx = p2.x - p1.x, dy = p2.y - p1.y;
  const float len_sq = dx * dx + dy * dy;
  float t = len_sq > 0.f
                ? ((center.x - p1.x) * dx + (center.y - p1.y) * dy) / len_sq
                : 0.f;
  t = std::clamp(t, 0.f, 1.f);
  const float nx = p1.x + t * dx - center.x;
  const float ny = p1.y + t * dy - center.y;
  return nx * nx + ny * ny <= radius * radius;
}

inline bool check_collision_point_triangle(const Vector2Type point,
                                           const Vector2Type p1,
                                           const Vector2Type p2,
                                           const Vector2Type p3) {
  const auto sign = [](Vector2Type a, Vector2Type b, Vector2Type c) {
    return (a.x - c.x) * (b.y - c.y) - (b.x - c.x) * (a.y - c.y);
  };
  const float d1 = sign(point, p1, p2);
  const float d2 = sign(point, p2, p3);
  const float d3 = sign(point, p3, p1);
  const bool neg = d1 < 0.f || d2 < 0.f || d3 < 0.f;
  const bool pos = d1 > 0.f || d2 > 0.f || d3 > 0.f;
  return !(neg && pos);
}

inline bool check_collision_point_poly(const Vector2Type point,
                                       const Vector2Type *points,
                                       const int point_count) {
  if (!points || point_count < 3)
    return false;
  bool inside = false;
  for (int i = 0, j = point_count - 1; i < point_count; j = i++) {
    const Vector2Type a = points[i], b = points[j];
    if ((a.y > point.y) != (b.y > point.y) &&
        point.x < (b.x - a.x) * (point.y - a.y) / (b.y - a.y) + a.x)
      inside = !inside;
  }
  return inside;
}

// Segment/segment intersection; writes the crossing point when hit.
inline bool check_collision_lines(const Vector2Type start1,
                                  const Vector2Type end1,
                                  const Vector2Type start2,
                                  const Vector2Type end2,
                                  Vector2Type *collision_point = nullptr) {
  const float d1x = end1.x - start1.x, d1y = end1.y - start1.y;
  const float d2x = end2.x - start2.x, d2y = end2.y - start2.y;
  const float denom = d1x * d2y - d1y * d2x;
  if (denom == 0.f)
    return false;
  const float t = ((start2.x - start1.x) * d2y - (start2.y - start1.y) * d2x) /
                  denom;
  const float u = ((start2.x - start1.x) * d1y - (start2.y - start1.y) * d1x) /
                  denom;
  if (t < 0.f || t > 1.f || u < 0.f || u > 1.f)
    return false;
  if (collision_point)
    *collision_point = Vector2Type{start1.x + t * d1x, start1.y + t * d1y};
  return true;
}

inline bool check_collision_spheres(const Vector3Type center1,
                                    const float radius1,
                                    const Vector3Type center2,
                                    const float radius2) {
  const float dx = center1.x - center2.x, dy = center1.y - center2.y,
              dz = center1.z - center2.z;
  const float r = radius1 + radius2;
  return dx * dx + dy * dy + dz * dz <= r * r;
}

inline bool check_collision_boxes(const BoundingBoxType box1,
                                  const BoundingBoxType box2) {
  return box1.min.x <= box2.max.x && box1.max.x >= box2.min.x &&
         box1.min.y <= box2.max.y && box1.max.y >= box2.min.y &&
         box1.min.z <= box2.max.z && box1.max.z >= box2.min.z;
}

inline bool check_collision_box_sphere(const BoundingBoxType box,
                                       const Vector3Type center,
                                       const float radius) {
  const float nx = std::clamp(center.x, box.min.x, box.max.x);
  const float ny = std::clamp(center.y, box.min.y, box.max.y);
  const float nz = std::clamp(center.z, box.min.z, box.max.z);
  const float dx = center.x - nx, dy = center.y - ny, dz = center.z - nz;
  return dx * dx + dy * dy + dz * dz <= radius * radius;
}

// The color texture of a render target, for draw_texture* calls.
inline TextureType texture_of(graphics::RenderTextureType &rt) {
#ifdef AFTER_HOURS_SOKOL
  return TextureType{static_cast<float>(rt.width),
                     static_cast<float>(rt.height), rt.color_img_id,
                     rt.tex_view_id, rt.sampler_id};
#else
  return [](const auto &r) -> TextureType {
    if constexpr (requires { r.texture; }) {
      return r.texture;
    } else {
      return TextureType{};
    }
  }(rt);
#endif
}

// Move-only owning texture. Unloads on destruction; update/readback go
// through update_texture_rgba/read_texture_rgba on every backend.
struct OwnedTexture {
  TextureType handle{};

  OwnedTexture() = default;
  explicit OwnedTexture(TextureType tex) : handle(tex) {}
  ~OwnedTexture() { reset(); }
  OwnedTexture(const OwnedTexture &) = delete;
  OwnedTexture &operator=(const OwnedTexture &) = delete;
  OwnedTexture(OwnedTexture &&other) noexcept : handle(other.handle) {
    other.handle = TextureType{};
  }
  OwnedTexture &operator=(OwnedTexture &&other) noexcept {
    if (this != &other) {
      reset();
      handle = other.handle;
      other.handle = TextureType{};
    }
    return *this;
  }

  static OwnedTexture load(const char *path) {
    return OwnedTexture{load_texture(path)};
  }
  static OwnedTexture from_rgba(std::span<const uint8_t> rgba, int w, int h,
                                int filter = TEXTURE_FILTER_BILINEAR) {
    return OwnedTexture{load_texture_from_rgba(rgba.data(), w, h, filter)};
  }

  bool valid() const {
#ifdef AFTER_HOURS_SOKOL
    return handle.img_id != 0;
#else
    return [](const auto &h) -> bool {
      if constexpr (requires { h.id; }) {
        return h.id != 0;
      } else {
        return h.width > 0 && h.height > 0;
      }
    }(handle);
#endif
  }
  int width() const { return static_cast<int>(handle.width); }
  int height() const { return static_cast<int>(handle.height); }

  void reset() {
    if (valid())
      unload_texture(handle);
    handle = TextureType{};
  }
  TextureType release() {
    TextureType out = handle;
    handle = TextureType{};
    return out;
  }

  bool update(std::span<const uint8_t> rgba,
              std::optional<RectangleType> rect = std::nullopt) {
    return update_texture_rgba(handle, rgba, rect);
  }
  std::optional<RGBACapture>
  readback(std::optional<RectangleType> rect = std::nullopt,
           bool flip = false) {
    return read_texture_rgba(handle, rect, flip);
  }
  void set_filter(int filter) { set_texture_filter(handle, filter); }
  void set_wrap(int wrap) { set_texture_wrap(handle, wrap); }
  void gen_mipmaps() { gen_texture_mipmaps(handle); }
};

// Move-only owning render target. ensure() (re)creates at a size;
// contents are lost on resize. Scope brackets begin/end_texture_mode.
struct RenderTarget {
  graphics::RenderTextureType rt{};
  bool owns = true;

  // Non-owning view (e.g. the graphics backend's headless target):
  // reset()/destruction leave the underlying target alive.
  static RenderTarget borrow(graphics::RenderTextureType &target) {
    RenderTarget out;
    out.rt = target;
    out.owns = false;
    return out;
  }

  RenderTarget() = default;
  ~RenderTarget() { reset(); }
  RenderTarget(const RenderTarget &) = delete;
  RenderTarget &operator=(const RenderTarget &) = delete;
  RenderTarget(RenderTarget &&other) noexcept : rt(other.rt), owns(other.owns) {
    other.rt = graphics::RenderTextureType{};
    other.owns = false;
  }
  RenderTarget &operator=(RenderTarget &&other) noexcept {
    if (this != &other) {
      reset();
      rt = other.rt;
      owns = other.owns;
      other.rt = graphics::RenderTextureType{};
      other.owns = false;
    }
    return *this;
  }

  bool valid() const {
#ifdef AFTER_HOURS_SOKOL
    return rt.color_img_id != 0;
#else
    return [](const auto &r) -> bool {
      if constexpr (requires { r.id; }) {
        return r.id != 0;
      } else {
        return false;
      }
    }(rt);
#endif
  }
  int width() const {
#ifdef AFTER_HOURS_SOKOL
    return rt.width;
#else
    return [](const auto &r) -> int {
      if constexpr (requires { r.texture.width; }) {
        return static_cast<int>(r.texture.width);
      } else {
        return 0;
      }
    }(rt);
#endif
  }
  int height() const {
#ifdef AFTER_HOURS_SOKOL
    return rt.height;
#else
    return [](const auto &r) -> int {
      if constexpr (requires { r.texture.height; }) {
        return static_cast<int>(r.texture.height);
      } else {
        return 0;
      }
    }(rt);
#endif
  }

  void ensure(int w, int h) {
    if (valid() && width() == w && height() == h)
      return;
    reset();
    rt = load_render_texture(w, h);
  }
  void reset() {
    if (owns && valid())
      unload_render_texture(rt);
    rt = graphics::RenderTextureType{};
    owns = true;
  }
  TextureType texture() { return texture_of(rt); }

  struct Scope {
    bool active = false;
    explicit Scope(RenderTarget &target) : active(target.valid()) {
      if (active)
        begin_texture_mode(target.rt);
    }
    ~Scope() {
      if (active)
        end_texture_mode();
    }
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;
  };
};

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
