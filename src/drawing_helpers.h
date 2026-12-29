
#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "config.h"

// Rect geometry lives beside the draw calls that consume it.
#include "corner_geometry.h"
#include "path.h"
#include "rect.h"

// Chord counts for curves, shared by the backends and readable by callers
// tessellating their own arcs. Included here as well as in the backend
// headers so the none and PSX backends, which draw no curves, still expose it.
#include "arc_segments.h"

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

// Upload a declared uniform block (shader_source.h) or one named float,
// where the backend has shaders at all. The none and PSX backends have no
// program to upload to, so these say false and do nothing -- a widget
// carrying an element shader still draws its ordinary colours there,
// rather than logging once per element per frame.
inline bool apply_shader_uniforms(graphics::ShaderType &shader,
                                  const void *data, std::size_t size) {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  return data && size && graphics::set_shader_uniforms(shader, data, size);
#else
  (void)shader; (void)data; (void)size;
  return false;
#endif
}
inline bool set_shader_float(graphics::ShaderType &shader, const char *name,
                             float value) {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  if (!name || !*name) return false;
  const int loc = graphics::get_shader_location(shader, name);
  if (loc < 0) return false;
  graphics::set_shader_value(shader, loc, &value,
                             graphics::SHADER_UNIFORM_FLOAT);
  return true;
#else
  (void)shader; (void)name; (void)value;
  return false;
#endif
}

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

// Rounded rects whose corner is a radius in pixels, not a fraction. The
// backend `roundness` is a fraction of HALF the short side, so a capsule is
// 1 rather than a half and a 6px corner on a 22px track is 12/22 --
// arithmetic that is correct only while the track stays 22px, and wrong in a
// way that still looks like a rounded rectangle. These take the radius the
// token already states; the fraction spellings stay for callers who mean a
// proportion.
//
// `roundness_for_px` capped its answer at 0.5 until now, which is a quarter
// of the short side: the pixel helpers that existed could not draw a capsule
// at all, and a 6px corner on a 22px track came out 5.5px. Anything drawn
// through them at more than a quarter of its short side gets rounder here,
// by the amount it was always asking for.
inline float roundness_for_px(const RectangleType rect, const float px) {
  const float s = std::min(rect.width, rect.height);
  if (!(s > 0.f) || !(px > 0.f))
    return 0.f;
  return std::min(1.f, px * 2.f / s);
}

inline void draw_rectangle_rounded_radius(
    const RectangleType rect, const float radius_px, const Color color,
    const int segments = 8,
    const std::bitset<4> corners = std::bitset<4>().set()) {
  draw_rectangle_rounded(rect, roundness_for_px(rect, radius_px), segments,
                         color, corners);
}

// The outline of the same shape. A partial corner mask has no thick backend
// call -- `draw_rectangle_rounded_lines_ex` rounds every corner -- so a thick
// partial outline walks inward a pixel at a time, shrinking the radius with
// the rect so the inner edge stays concentric. Thickness rounds to whole
// pixels on that path, the way sokol's lines_ex already does.
inline void draw_rectangle_rounded_lines_radius(
    const RectangleType rect, const float radius_px, const float thickness,
    const Color color, const int segments = 8,
    const std::bitset<4> corners = std::bitset<4>().set()) {
  if (!(thickness > 0.f))
    return;
  if (corners.all()) {
    draw_rectangle_rounded_lines_ex(rect, roundness_for_px(rect, radius_px),
                                    segments, thickness, color);
    return;
  }
  const int layers = std::max(1, static_cast<int>(std::round(thickness)));
  for (int i = 0; i < layers; ++i) {
    const float inset = static_cast<float>(i);
    const RectangleType r{rect.x + inset, rect.y + inset,
                          rect.width - 2.f * inset,
                          rect.height - 2.f * inset};
    if (!(r.width > 0.f) || !(r.height > 0.f))
      break;
    draw_rectangle_rounded_lines(
        r, roundness_for_px(r, std::max(0.f, radius_px - inset)), segments,
        color, corners);
  }
}

// Rotation in degrees, clockwise, about the rect's centre -- the rotated
// backend call's own convention, with the radius resolved against the
// unrotated rect, which is the shape being turned.
inline void draw_rectangle_rounded_rotated_radius(
    const RectangleType rect, const float radius_px, const Color color,
    const float rotation, const int segments = 8,
    const std::bitset<4> corners = std::bitset<4>().set()) {
  draw_rectangle_rounded_rotated(rect, roundness_for_px(rect, radius_px),
                                 segments, color, corners, rotation);
}

// The earlier pixel spellings, kept: they are the all-corners cases above.
inline void draw_rectangle_rounded_px(const RectangleType rect,
                                        const float px, const Color color,
                                        const int segments = 8) {
  draw_rectangle_rounded_radius(rect, px, color, segments);
}

inline void draw_rectangle_rounded_lines_px(const RectangleType rect,
                                              const float px,
                                              const float thickness,
                                              const Color color,
                                              const int segments = 8) {
  draw_rectangle_rounded_lines_radius(rect, px, thickness, color, segments);
}

// One stop of a linear gradient. `position` runs 0..1 along the gradient
// axis, left to right or top to bottom.
struct GradientStop {
  float position = 0.f;
  Color color{0, 0, 0, 255};
};

inline Color gradient_lerp(Color a, Color b, float t) {
  t = std::clamp(t, 0.f, 1.f);
  const auto ch = [t](unsigned char x, unsigned char y) {
    return static_cast<unsigned char>(static_cast<float>(x) +
                                      (static_cast<float>(y) - static_cast<float>(x)) * t + 0.5f);
  };
  return Color{ch(a.r, b.r), ch(a.g, b.g), ch(a.b, b.b), ch(a.a, b.a)};
}

// The stops a gradient actually paints, in order. Positions clamp to 0..1
// and the end colours extend to the edges, the way CSS reads them, so a
// caller can name only the interesting middle. Two stops may share a
// position, which paints a hard edge there; their order decides which
// colour owns each side, so the sort is stable. Empty stays empty, and one
// stop is that colour flat.
inline std::vector<GradientStop>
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

// A rounded-rect outline, held on the stack. Segments clamp at 64 per
// corner, which is smoother than any UI corner needs and keeps a gradient
// from allocating in the render pass.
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

// The same perimeter walk as draw_uniform_border, so a gradient and the
// border around it agree about where the corner is. A sharp corner
// contributes its one point and a rounded one its arc; the straight edges
// are just the chords between consecutive corners.
inline GradientPolygon rounded_gradient_polygon(RectangleType rect,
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

inline GradientPolygon rounded_gradient_polygon(RectangleType rect,
                                                CornerShape shape,
                                                int segments) {
  const RoundedOutline outline = rounded_outline(rect, shape, segments);
  GradientPolygon polygon;
  for (size_t i = 0; i < outline.count; ++i)
    polygon.push(outline.points[i]);
  polygon.finish();
  return polygon;
}

// Sutherland-Hodgman against one slab of the gradient axis. This is what
// makes interior stops exact: colour is only linear between two stops, so
// a triangle crossing a stop would smear the kink across itself and the
// result would depend on the tessellation. Inside a slab the colour is
// affine in position, and vertex interpolation reproduces it exactly.
inline GradientPolygon clip_gradient_slab(const GradientPolygon &polygon,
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

inline void paint_gradient_polygon(RectangleType, const GradientPolygon &,
                                   std::span<const GradientStop>, bool);

// `stops` is normalized: at least two, in order, covering 0..1.
inline void draw_rounded_gradient_stops(RectangleType rect, float roundness,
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
  paint_gradient_polygon(
      rect, rounded_gradient_polygon(rect, roundness, segments, corners),
      stops, horizontal);
}

inline void paint_gradient_polygon(RectangleType rect,
                                   const GradientPolygon &polygon,
                                   std::span<const GradientStop> stops,
                                   bool horizontal) {
  if (polygon.count < 3)
    return;
  const float origin = horizontal ? rect.x : rect.y;
  const float extent = horizontal ? rect.width : rect.height;
  for (size_t i = 0; i + 1 < stops.size(); ++i) {
    const GradientStop &a = stops[i];
    const GradientStop &b = stops[i + 1];
    if (!(b.position > a.position))
      continue; // a hard edge: the slabs beside it own both sides
    const GradientPolygon slab = clip_gradient_slab(
        polygon, horizontal, origin + extent * a.position,
        origin + extent * b.position);
    if (slab.count < 3)
      continue;
    // The slab is convex, being part of a convex outline, so a fan from its
    // first point tiles it.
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

} // namespace detail

// A linear gradient shaped by rounded corners, the way a flat fill is. The
// backend gradient calls take a plain rectangle and know nothing about
// corners, so this tessellates the outline itself and colours each vertex
// by where it sits on the gradient axis; sharp corners, mixed masks, a
// zero roundness, and rotation through push_rotation all fall out of the
// same path. Coordinates keep their fractions, where raylib's gradient
// calls truncate to whole pixels. Records one gradient_h/gradient_v on
// every backend, corners and stops included.
inline void draw_rectangle_rounded_gradient(const RectangleType rect,
                                            const float roundness,
                                            const int segments,
                                            const std::bitset<4> corners,
                                            std::span<const GradientStop> stops,
                                            const bool horizontal = true) {
  const std::vector<GradientStop> normalized = normalized_gradient_stops(stops);
  detail::draw_rounded_gradient_stops(rect, roundness, segments, corners,
                                      normalized, horizontal);
}

inline void draw_rectangle_rounded_gradient(const RectangleType rect,
                                            const float roundness,
                                            const int segments,
                                            const std::bitset<4> corners,
                                            const Color from, const Color to,
                                            const bool horizontal = true) {
  const std::array<GradientStop, 2> stops{GradientStop{0.f, from},
                                          GradientStop{1.f, to}};
  detail::draw_rounded_gradient_stops(rect, roundness, segments, corners,
                                      stops, horizontal);
}

// A radial fill and the vignette built on it: one tessellated mesh with a
// colour per vertex, not ten translucent ellipses banding over art.
// `inner`/`outer` are elliptical radii as fractions of the half-size, so
// inner 0.55 leaves the middle alone and the corners (1.41) take the full
// colour. Smoothstepped between them.
inline void draw_radial_fill(const RectangleType rect, const Color centre,
                             const Color edge, const float inner = 0.f,
                             const float outer = 1.f, const int cells = 24) {
  if (!(rect.width > 0.f) || !(rect.height > 0.f) || cells < 1)
    return;
  const float cx = rect.x + rect.width / 2.f, cy = rect.y + rect.height / 2.f;
  auto colour_at = [&](float x, float y) {
    const float dx = (x - cx) / (rect.width / 2.f);
    const float dy = (y - cy) / (rect.height / 2.f);
    const float d = std::sqrt(dx * dx + dy * dy);
    float t = outer > inner ? (d - inner) / (outer - inner) : 1.f;
    t = std::clamp(t, 0.f, 1.f);
    return gradient_lerp(centre, edge, t * t * (3.f - 2.f * t));
  };
  std::vector<Vector2Type> points;
  std::vector<Color> colours;
  points.reserve(size_t(cells) * cells * 6);
  colours.reserve(size_t(cells) * cells * 6);
  for (int j = 0; j < cells; ++j)
    for (int i = 0; i < cells; ++i) {
      const float x0 = rect.x + rect.width * i / cells;
      const float x1 = rect.x + rect.width * (i + 1) / cells;
      const float y0 = rect.y + rect.height * j / cells;
      const float y1 = rect.y + rect.height * (j + 1) / cells;
      for (Vector2Type p : {Vector2Type{x0, y0}, {x1, y0}, {x1, y1},
                            {x0, y0}, {x1, y1}, {x0, y1}}) {
        points.push_back(p);
        colours.push_back(colour_at(p.x, p.y));
      }
    }
  detail::draw_vertex_colored_triangles(points.data(), colours.data(), points.size());
}

inline void draw_vignette(const RectangleType rect,
                          const Color color = Color{0, 0, 0, 180},
                          const float inner = 0.55f,
                          const float outer = 1.35f) {
  Color clear = color;
  clear.a = 0;
  draw_radial_fill(rect, clear, color, inner, outer);
}

namespace detail {
inline std::string corner_detail(CornerShape shape, int segments) {
  return "radii=" + std::to_string(shape.radii.tl) + "," +
         std::to_string(shape.radii.tr) + "," + std::to_string(shape.radii.br) +
         "," + std::to_string(shape.radii.bl) + ";curve=" +
         (shape.curve == CornerCurve::Continuous ? "continuous" : "circular") +
         ";segments=" + std::to_string(segments);
}

// The triangles between two outlines, with the border ring's own ownership
// rules: a lone edge owns the full arc at both of its ends. `only_edge` is a
// BorderEdge value, or -1 for the whole ring.
template <typename Emit>
void for_each_rounded_ring_triangle(const RoundedOutline &outer,
                                    const RoundedOutline &inner,
                                    int only_edge, Emit &&emit) {
  if (outer.count == 0 || outer.count != inner.count)
    return;
  const auto draws = [only_edge](int side) {
    return only_edge < 0 || only_edge == 4 || only_edge == side;
  };
  const int per_corner = outer.steps + 1;
  const auto join = [&](size_t a, size_t b) {
    emit(outer.points[a], inner.points[a], outer.points[b]);
    emit(outer.points[b], inner.points[a], inner.points[b]);
  };
  for (size_t i = 1; i < outer.count; ++i) {
    const int corner = static_cast<int>(i) / per_corner;
    const int step = static_cast<int>(i) % per_corner;
    if (draws(corner) || (step > 0 && draws((corner + 1) % 4)))
      join(i - 1, i);
  }
  if (draws(0))
    join(outer.count - 1, 0);
}

inline RoundedOutline inner_outline(RectangleType rect, CornerShape shape,
                                    int segments, float thickness,
                                    int only_edge = -1) {
  const float width =
      std::min(thickness, std::min(rect.width, rect.height) * .5f);
  RoundedOutline inner = rounded_outline(
      {rect.x + width, rect.y + width, rect.width - width * 2.f,
       rect.height - width * 2.f},
      CornerShape{shape.radii.offset(-width), shape.curve}, segments);
  // A lone stroke at a square end extends to the edge instead of leaving
  // half of a miter unpainted, the fix the scalar border already carries.
  if (only_edge >= 0 && only_edge < 4) {
    const RoundedOutline outer = rounded_outline(rect, shape, segments);
    const std::array<float, 4> radii{outer.radii.tr, outer.radii.br,
                                     outer.radii.bl, outer.radii.tl};
    const int per_corner = inner.steps + 1;
    for (int corner = 0; corner < 4; ++corner) {
      if (radii[corner] > 0.f)
        continue;
      for (int i = 0; i < per_corner; ++i) {
        const size_t at = static_cast<size_t>(corner * per_corner + i);
        if (only_edge == 0 || only_edge == 2)
          inner.points[at].x = outer.points[at].x;
        else
          inner.points[at].y = outer.points[at].y;
      }
    }
  }
  return inner;
}
} // namespace detail

// A rect whose corners are four radii and a curve (src/corner_geometry.h).
// The fan is from the centre: the shape is convex and the centre is inside
// it, so it tiles without overlap, which matters for a translucent shadow.
// Raylib's DrawRectangleCustom is not an option here -- its filler strips
// size themselves from one corner while assuming the neighbour matches, so
// unequal radii leave holes, and its overlapping strips double-blend.
inline void draw_rectangle_corners(const RectangleType rect, CornerShape shape,
                                   const int segments, const Color color) {
  if (capture::enabled()) {
    const std::string text = detail::corner_detail(shape, segments);
    capture::record("rectangle_rounded", rect, color, text.c_str());
  } else {
    capture::record("rectangle_rounded", rect, color);
  }
  if (!(rect.width > 0.f) || !(rect.height > 0.f) || color.a == 0)
    return;
  const RoundedOutline outline = rounded_outline(rect, shape, segments);
  const Vector2Type centre{rect.x + rect.width * .5f,
                           rect.y + rect.height * .5f};
  std::array<Vector2Type, 3 * 260> points{};
  std::array<Color, 3 * 260> colors{};
  size_t count = 0;
  for (size_t i = 0; i < outline.count; ++i) {
    const Vector2Type a = outline.points[i];
    const Vector2Type b = outline.points[(i + 1) % outline.count];
    if (a.x == b.x && a.y == b.y)
      continue;
    for (Vector2Type p : {centre, a, b}) {
      points[count] = p;
      colors[count++] = color;
    }
  }
  detail::draw_vertex_colored_triangles(points.data(), colors.data(), count);
}

// A one-pixel ring inside the rect, deterministic across backends where a
// line strip is not.
inline void draw_rectangle_corners_lines(const RectangleType rect,
                                         CornerShape shape,
                                         const int segments,
                                         const Color color) {
  if (capture::enabled()) {
    const std::string text = detail::corner_detail(shape, segments);
    capture::record("rectangle_rounded_lines", rect, color, text.c_str());
  } else {
    capture::record("rectangle_rounded_lines", rect, color);
  }
  if (!(rect.width > 0.f) || !(rect.height > 0.f) || color.a == 0)
    return;
  std::array<Vector2Type, 6 * 260> points{};
  std::array<Color, 6 * 260> colors{};
  size_t count = 0;
  detail::for_each_rounded_ring_triangle(
      rounded_outline(rect, shape, segments),
      detail::inner_outline(rect, shape, segments, 1.f), -1,
      [&](Vector2Type a, Vector2Type b, Vector2Type c) {
        for (Vector2Type p : {a, b, c}) {
          points[count] = p;
          colors[count++] = color;
        }
      });
  detail::draw_vertex_colored_triangles(points.data(), colors.data(), count);
}

inline void draw_rectangle_corners_gradient(
    const RectangleType rect, CornerShape shape, const int segments,
    std::span<const GradientStop> stops, const bool horizontal = true) {
  const std::vector<GradientStop> normalized =
      normalized_gradient_stops(stops);
  if (normalized.size() < 2)
    return;
  if (capture::enabled()) {
    const std::string text = ";" + detail::corner_detail(shape, segments);
    capture::record_gradient(horizontal, rect, normalized.front().color,
                             normalized.back().color, text.c_str());
  }
  if (!(rect.width > 0.f) || !(rect.height > 0.f))
    return;
  detail::GradientPolygon polygon;
  const RoundedOutline outline = rounded_outline(rect, shape, segments);
  for (size_t i = 0; i < outline.count; ++i)
    polygon.push(outline.points[i]);
  polygon.finish();
  detail::paint_gradient_polygon(rect, polygon, normalized, horizontal);
}

inline void draw_rectangle_corners_gradient(const RectangleType rect,
                                            CornerShape shape,
                                            const int segments,
                                            const Color from, const Color to,
                                            const bool horizontal = true) {
  const std::array<GradientStop, 2> stops{GradientStop{0.f, from},
                                          GradientStop{1.f, to}};
  draw_rectangle_corners_gradient(rect, shape, segments,
                                  std::span<const GradientStop>(stops),
                                  horizontal);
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

// A path, filled or stroked (src/path.h holds the geometry). The flat forms
// are what the UI command buffer replays, since a command carries points it
// already resolved against a widget rather than curves to re-flatten.
inline void draw_flat_path_filled(const FlatPath &flat, const Color color) {
  if (flat.empty() || color.a == 0)
    return;
  capture::record("path_filled", flat.bounds(), color, "");
  for (const FlatSubpath &subpath : flat.subpaths)
    for (const auto &t : triangulate_polygon(subpath.points))
      draw_triangle(t[0], t[1], t[2], color);
}

inline void draw_flat_path_stroked(const FlatPath &flat, const float width,
                                   const Color color,
                                   const DashPattern &dash = {}) {
  if (flat.empty() || color.a == 0 || !(width > 0.f))
    return;
  capture::record("path_stroked", flat.bounds(), color, "");
  for (const FlatSubpath &subpath : flat.subpaths) {
    for (const std::vector<Vector2Type> &run : path_stroke_runs(subpath, dash)) {
      for (size_t i = 0; i + 1 < run.size(); ++i)
        draw_line_ex(run[i], run[i + 1], width, color);
      // A disc at each joint, the way the splines join: two thick segments
      // at an angle leave a notch on the outside of the bend. Butt ends stay
      // butt, so a dash measures what it says; a run that came back to its
      // start is a join rather than an end and gets its disc too.
      if (width > 1.f) {
        for (size_t i = 1; i + 1 < run.size(); ++i)
          draw_circle_v(run[i], width * 0.5f, color);
        if (run.size() > 2 && run.front().x == run.back().x &&
            run.front().y == run.back().y)
          draw_circle_v(run.front(), width * 0.5f, color);
      }
    }
  }
}

inline void draw_path_filled(const Path &path, const Color color,
                             const float tolerance = 0.25f) {
  draw_flat_path_filled(flatten_path(path, tolerance), color);
}

inline void draw_path_stroked(const Path &path, const float width,
                              const Color color, const DashPattern &dash = {},
                              const float tolerance = 0.25f) {
  draw_flat_path_stroked(flatten_path(path, tolerance), width, color, dash);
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

// One blit in a named blend mode, for the compositing loop that used to wrap
// every textured draw in its own begin/end pair outside the library's sight.
// The scope restores whatever was active, a mode already active costs no
// state change (blend::transitions_this_frame proves it), and
// Mode::CustomSeparate means the factors currently set -- pass a
// blend::Separate to name them for this blit alone.
inline void draw_texture_pro(const TextureType tex, const RectangleType src,
                             const RectangleType dest,
                             const Vector2Type origin, const float rotation,
                             const Color tint, const int filter,
                             const blend::Mode mode) {
  const blend_scope scope(mode);
#ifdef AFTER_HOURS_BACKEND_PSX
  (void)filter;
  draw_texture_pro(tex, src, dest, origin, rotation, tint);
#else
  draw_texture_pro(tex, src, dest, origin, rotation, tint, filter);
#endif
}

inline void draw_texture_pro(const TextureType tex, const RectangleType src,
                             const RectangleType dest,
                             const Vector2Type origin, const float rotation,
                             const Color tint, const blend::Mode mode) {
  draw_texture_pro(tex, src, dest, origin, rotation, tint, -1, mode);
}

inline void draw_texture_pro(const TextureType tex, const RectangleType src,
                             const RectangleType dest,
                             const Vector2Type origin, const float rotation,
                             const Color tint, const blend::Separate &separate) {
  const blend_separate_scope scope(separate);
#ifdef AFTER_HOURS_BACKEND_PSX
  draw_texture_pro(tex, src, dest, origin, rotation, tint);
#else
  draw_texture_pro(tex, src, dest, origin, rotation, tint, -1);
#endif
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
  static OwnedTexture load(const char *path, TextureOptions options) {
    return OwnedTexture{load_texture(path, options)};
  }
  static OwnedTexture from_rgba(std::span<const uint8_t> rgba, int w, int h,
                                TextureOptions options) {
    return OwnedTexture{load_texture_from_rgba(rgba.data(), w, h, options)};
  }
  static OwnedTexture from_rgba(std::span<const uint8_t> rgba, int w, int h,
                                int filter = TEXTURE_FILTER_TRILINEAR) {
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
  // 1 is off. Anything above that promotes the filter to trilinear, since
  // anisotropy needs mip levels to sample between; see texture_sampling.h.
  void set_anisotropy(int anisotropy) {
    set_texture_anisotropy(handle, anisotropy);
  }
  [[nodiscard]] int anisotropy() const { return texture_anisotropy(handle); }
  [[nodiscard]] int filter() const { return texture_filter(handle); }
  void set_wrap(int wrap) { set_texture_wrap(handle, wrap); }
  void gen_mipmaps() { gen_texture_mipmaps(handle); }
  TextureOptions options() const { return texture_options(handle); }
  int mip_levels() const { return texture_mip_levels(handle); }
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

// A clip region a scissor cannot say: a rectangle turned about its centre,
// with the same rounded corners a fill gets. Coordinates are frame-logical,
// because that is the space the offscreen target and the composite share.
struct RotatedClipShape {
  RectangleType rect{};
  float rotation = 0.f;
  float roundness = 0.f;
  int segments = 8;
  std::bitset<4> corners;
  std::optional<CornerShape> corner_shape;
  Transform2D transform;
  bool exact = false;

  bool operator==(const RotatedClipShape &o) const {
    const auto same_shape =
        corner_shape.has_value() == o.corner_shape.has_value() &&
        (!corner_shape ||
         (corner_shape->radii == o.corner_shape->radii &&
          corner_shape->curve == o.corner_shape->curve));
    return rect.x == o.rect.x && rect.y == o.rect.y &&
           rect.width == o.rect.width && rect.height == o.rect.height &&
           rotation == o.rotation && roundness == o.roundness &&
           segments == o.segments && corners == o.corners && same_shape &&
           transform.m == o.transform.m && exact == o.exact;
  }

  [[nodiscard]] Vector2Type centre() const {
    return {rect.x + rect.width * .5f, rect.y + rect.height * .5f};
  }
  [[nodiscard]] bool contains(Vector2Type point) const {
    if (!(rect.width > 0.f) || !(rect.height > 0.f))
      return false;
    const Vector2Type c = centre();
    const float rad = -rotation * PI / 180.f;
    const float co = std::cos(rad), si = std::sin(rad);
    const float dx = point.x - c.x, dy = point.y - c.y;
    Vector2Type local{c.x + dx * co - dy * si, c.y + dx * si + dy * co};
    if (!transform.is_identity()) {
      const auto inv = transform.inverse();
      if (!inv)
        return false;
      const auto mapped = inv->try_map(point);
      if (!mapped)
        return false;
      local = *mapped;
    }
    const auto polygon =
        corner_shape ? detail::rounded_gradient_polygon(rect, *corner_shape,
                                                        segments)
                     : detail::rounded_gradient_polygon(rect, roundness,
                                                        segments, corners);
    bool inside = false;
    for (size_t i = 0, j = polygon.count - 1; i < polygon.count; j = i++) {
      const Vector2Type a = polygon.points[i], b = polygon.points[j];
      if ((a.y > local.y) != (b.y > local.y) &&
          local.x < (b.x - a.x) * (local.y - a.y) / (b.y - a.y) + a.x)
        inside = !inside;
    }
    return inside;
  }
  [[nodiscard]] RectangleType bounds() const {
    if (!transform.is_identity())
      return transform.bounds(rect);
    const Vector2Type c = centre();
    const float rad = rotation * PI / 180.f;
    const float co = std::abs(std::cos(rad)), si = std::abs(std::sin(rad));
    const float w = rect.width * co + rect.height * si;
    const float h = rect.width * si + rect.height * co;
    return {c.x - w * .5f, c.y - h * .5f, w, h};
  }
};

inline bool rotated_clip_supported() {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  // The same question every clip asks: can a detour be taken from here?
  // Sokol's readable frame answers yes in a window too, and a caller
  // already in a target nests instead of being refused.
  return offscreen_detour_available();
#else
  return false;
#endif
}

namespace detail {
// Targets keyed by physical size and capped: steady state creates none, and
// a resize drag does not keep every size it passed through. The pool itself
// is leaked on purpose, since a static destructor would run after the GPU
// context it would try to free into.
struct ClipTargetPool {
  struct Entry {
    std::unique_ptr<RenderTarget> target;
    bool in_use = false;
  };
  std::uint64_t epoch = 0;
  std::vector<Entry> targets;
  RenderTarget *acquire(int w, int h) {
    if (epoch != graphics::context_epoch()) {
      epoch = graphics::context_epoch();
      for (auto &e : targets)
        e.target->owns = false;
      targets.clear();
    }
    // In use matters now that clips nest: a rotated card inside a
    // rotated card at the same size must not get the target its parent
    // is still painting into.
    for (auto &e : targets)
      if (!e.in_use && e.target->width() == w && e.target->height() == h) {
        e.in_use = true;
        return e.target.get();
      }
    auto target = std::make_unique<RenderTarget>();
    target->ensure(w, h);
    if (!target->valid())
      return nullptr;
    while (targets.size() >= 8) {
      const auto stale = std::find_if(targets.begin(), targets.end(),
                                      [](const Entry &e) { return !e.in_use; });
      if (stale == targets.end())
        break;
      targets.erase(stale);
    }
    targets.push_back(Entry{std::move(target), true});
    return targets.back().target.get();
  }
  void release(RenderTarget *target) {
    for (auto &e : targets)
      if (e.target.get() == target)
        e.in_use = false;
  }
};
inline ClipTargetPool &clip_target_pool() {
  static ClipTargetPool *pool = new ClipTargetPool();
  return *pool;
}

inline void erase_clip_complement(const RotatedClipShape &shape,
                                  RectangleType bounds) {
  const auto flat =
      shape.corner_shape
          ? rounded_gradient_polygon(shape.rect, *shape.corner_shape,
                                     shape.segments)
          : rounded_gradient_polygon(shape.rect, shape.roundness,
                                     shape.segments, shape.corners);
  if (flat.count < 3)
    return;
  const Vector2Type c = shape.centre();
  const float rad = shape.rotation * PI / 180.f;
  const float co = std::cos(rad), si = std::sin(rad);
  std::array<Vector2Type, 268> points{};
  float area = 0.f;
  for (size_t i = 0; i < flat.count; ++i) {
    const float dx = flat.points[i].x - c.x, dy = flat.points[i].y - c.y;
    points[i] = shape.transform.is_identity()
                    ? Vector2Type{c.x + dx * co - dy * si,
                                  c.y + dx * si + dy * co}
                    : shape.transform.map(flat.points[i]);
  }
  for (size_t i = 0; i < flat.count; ++i) {
    const Vector2Type a = points[i], b = points[(i + 1) % flat.count];
    area += a.x * b.y - b.x * a.y;
  }
  // The union of the outward half-plane of every edge is exactly the
  // complement of a convex shape, which a rounded rectangle always is.
  const float reach = bounds.width + bounds.height + 8.f;
  const float sign = area >= 0.f ? 1.f : -1.f;
  for (size_t i = 0; i < flat.count; ++i) {
    const Vector2Type a = points[i], b = points[(i + 1) % flat.count];
    const float ex = b.x - a.x, ey = b.y - a.y;
    const float len = std::sqrt(ex * ex + ey * ey);
    if (len <= 0.f)
      continue;
    const Vector2Type dir{ex / len, ey / len};
    const Vector2Type out{sign * dir.y, -sign * dir.x};
    const Vector2Type p0{a.x - dir.x * reach, a.y - dir.y * reach};
    const Vector2Type p1{b.x + dir.x * reach, b.y + dir.y * reach};
    const Vector2Type p2{p1.x + out.x * reach, p1.y + out.y * reach};
    const Vector2Type p3{p0.x + out.x * reach, p0.y + out.y * reach};
    draw_triangle(p0, p1, p2, Color{255, 255, 255, 255});
    draw_triangle(p0, p2, p3, Color{255, 255, 255, 255});
  }
}

inline blend::Separate erase_blend() {
  blend::Separate s;
  s.src_rgb = blend::Factor::Zero;
  s.dst_rgb = blend::Factor::Zero;
  s.src_alpha = blend::Factor::Zero;
  s.dst_alpha = blend::Factor::Zero;
  return s;
}

// One offscreen pass over the shapes' intersected bounds. Content draws in
// ordinary frame coordinates, then everything outside every shape is erased
// and what is left composites back where it was painted, so paint order
// against the rest of the frame does not move.
struct RotatedClipDetour {
  std::vector<RotatedClipShape> shapes;
  RectangleType bounds{};
  RenderTarget *target = nullptr;
  bool active = false;
  bool empty = false;
  blend::Mode previous_blend = blend::Mode::Alpha;
  blend::Separate previous_separate;
  std::optional<std::array<int, 4>> scissor;
  void restore_scissor() {
    if (scissor)
      begin_scissor_mode((*scissor)[0], (*scissor)[1], (*scissor)[2],
                         (*scissor)[3]);
  }

  // Raylib's own alpha mode blends the alpha channel by src alpha too, so
  // half-transparent content would record quarter alpha and composite
  // wrong. Separate src-over is what sokol's pipeline already does.
  void apply_content_blend() { set_blend_mode_separate(blend::Separate{}); }

  bool begin(std::span<const RotatedClipShape> wanted) {
    shapes.assign(wanted.begin(), wanted.end());
    active = false;
    empty = shapes.empty();
    if (empty)
      return true;
    bounds = shapes.front().bounds();
    for (size_t i = 1; i < shapes.size(); ++i) {
      const RectangleType b = shapes[i].bounds();
      const float x0 = std::max(bounds.x, b.x);
      const float y0 = std::max(bounds.y, b.y);
      const float x1 = std::min(bounds.x + bounds.width, b.x + b.width);
      const float y1 = std::min(bounds.y + bounds.height, b.y + b.height);
      bounds = {x0, y0, x1 - x0, y1 - y0};
    }
    if (!(bounds.width > 0.f) || !(bounds.height > 0.f)) {
      empty = true;
      return true;
    }
    const float x0 = std::floor(bounds.x), y0 = std::floor(bounds.y);
    bounds = {x0, y0, std::ceil(bounds.x + bounds.width) - x0,
              std::ceil(bounds.y + bounds.height) - y0};
    if (!rotated_clip_supported())
      return false;
    // One clip story: this detour nests on the texture-mode and
    // draw-transform stacks the rounded clip and glass use, so it
    // composes inside either and restores scissor, transform and blend
    // the same way they do. It used to end the frame, commit, and begin
    // the frame again, which only worked while targets could not nest.
    const float scale = std::clamp(current_target_scale(), 1.f, 4.f);
    target = clip_target_pool().acquire(
        std::max(1, static_cast<int>(std::ceil(bounds.width * scale))),
        std::max(1, static_cast<int>(std::ceil(bounds.height * scale))));
    if (!target)
      return false;
    scissor = draw_transform_detail::scissor();
    if (scissor)
      end_scissor_mode();
    if (!begin_texture_mode(target->rt)) {
      clip_target_pool().release(target);
      target = nullptr;
      restore_scissor();
      return false;
    }
    active = true;
#ifdef AFTER_HOURS_USE_RAYLIB
    // The erase quad below clears colour only. A pooled target that held
    // a model last frame would otherwise depth-test this frame's model
    // against it; sokol clears depth when its pass begins.
    detail_lowlevel::backend_clear_depth();
#endif
    push_draw_transform(scale, -bounds.x, -bounds.y);
    previous_blend = blend::current();
    previous_separate = blend::current_separate();
    {
      blend_separate_scope erase(erase_blend());
      draw_rectangle(bounds, Color{255, 255, 255, 255});
    }
    apply_content_blend();
    return true;
  }

  void end() {
    if (!active)
      return;
    active = false;
    {
      blend_separate_scope erase(erase_blend());
      for (const auto &shape : shapes)
        erase_clip_complement(shape, bounds);
    }
    if (previous_blend == blend::Mode::CustomSeparate)
      set_blend_mode_separate(previous_separate);
    else
      set_blend_mode(previous_blend);
    if (draw_transform_detail::scissor())
      end_scissor_mode();
    pop_draw_transform();
    end_texture_mode();
    resume_draw_transform();
    restore_scissor();
    const float w = static_cast<float>(target->width());
    const float h = static_cast<float>(target->height());
    // The target holds premultiplied colour, having been drawn over
    // transparency with ordinary alpha blending; src-over would darken
    // every translucent pixel a second time.
    blend_scope composite(blend::Mode::AlphaPremultiply);
#ifdef AFTER_HOURS_USE_RAYLIB
    const RectangleType src{0.f, 0.f, w, -h};
#else
    const RectangleType src{0.f, 0.f, w, h};
#endif
    draw_texture_pro(target->texture(), src, bounds, {0.f, 0.f}, 0.f,
                     Color{255, 255, 255, 255});
    clip_target_pool().release(target);
    target = nullptr;
  }
};
} // namespace detail

// Draw `fn` clipped to every shape at once. This is an offscreen pass over
// the shapes' bounds, not a state change, which is why it takes a callback
// and why the UI only reaches for it when a container asks. Returns false
// without drawing where no detour can be taken (a sokol swapchain pass
// before the readable frame, none, PSX), so the caller decides what its
// fallback is. Callers already in a target nest.
template <typename Fn>
inline bool with_rotated_clip(std::span<const RotatedClipShape> shapes,
                              Fn &&fn) {
  detail::RotatedClipDetour detour;
  if (!detour.begin(shapes))
    return false;
  if (!detour.empty)
    fn();
  detour.end();
  return true;
}
template <typename Fn>
inline bool with_rotated_clip(const RotatedClipShape &shape, Fn &&fn) {
  return with_rotated_clip(std::span<const RotatedClipShape>(&shape, 1),
                           std::forward<Fn>(fn));
}

// RAII scissor: begins on construction, ends on destruction. Nesting
// replaces rather than intersects, matching begin_scissor_mode.
// A pass into another target can't inherit the caller's scissor: the
// rectangle names pixels in the frame around it, not in a shadow map or
// capture. Restores it in the coordinates it was asked for, so the
// backend maps it through whatever camera or detour is up again.
struct SuspendedScissor {
  std::optional<std::array<int, 4>> saved = draw_transform_detail::scissor();
  SuspendedScissor() {
    if (saved)
      end_scissor_mode();
  }
  ~SuspendedScissor() {
    if (saved)
      begin_scissor_mode((*saved)[0], (*saved)[1], (*saved)[2], (*saved)[3]);
  }
  SuspendedScissor(const SuspendedScissor &) = delete;
  SuspendedScissor &operator=(const SuspendedScissor &) = delete;
};

struct ScopedScissor {
  ScopedScissor(const int x, const int y, const int width, const int height) {
    begin_scissor_mode(x, y, width, height);
  }
  ~ScopedScissor() { end_scissor_mode(); }
  ScopedScissor(const ScopedScissor &) = delete;
  ScopedScissor &operator=(const ScopedScissor &) = delete;
};

} // namespace afterhours
