
#pragma once

#include "../../arc_segments.h"
#include "../../blend.h"
#include "../../draw_transform.h"
#include "../../rounded_rect.h"
#include "../../texture_sampling.h"

#include <array>
#include <bitset>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <tuple>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

#include "../../developer.h"
#include "../../capture.h"
#include "../../low_level_state.h"
#include "../../warn_once.h"
#include "../../render_capture.h"
#include "../../graphics.h"
#include "../../render_counters.h"
#include "../../plugins/color.h"
#include "../../plugins/texture_manager.h"
#include "font_helper.h"
#include "image_decode.h"

namespace afterhours {

namespace metal_draw_detail {
inline void set_color(const Color c) { sgl_c4b(c.r, c.g, c.b, c.a); }
} // namespace metal_draw_detail

// Forward declaration: draw_line_ex (below) calls draw_circle_v for round
// end-caps, but draw_circle_v is defined further down. Declare it here so the
// call site compiles regardless of definition order.
inline void draw_circle_v(Vector2Type center, float radius, Color color);
inline bool draw_shader_rect(graphics::ShaderType &shader, RectangleType rect,
                             Color tint);

inline void draw_text_ex(const afterhours::Font font, const char *content,
                         const Vector2Type position, const float font_size,
                         const float spacing, const Color color,
                         const float = 0.0f,
                         const float = 0.0f, const float = 0.0f) {
  capture::record("text", RectangleType{position.x, position.y, 0.f, font_size},
                  color, content ? content : "");
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  if (!ctx)
    return;
  int fid = (font.id != FONS_INVALID) ? font.id
                                      : graphics::metal_detail::g_active_font;
  if (fid == FONS_INVALID)
    return;
  fonsSetFont(ctx, fid);
  fonsSetAlign(ctx, FONS_ALIGN_LEFT | FONS_ALIGN_TOP);
  fonsSetColor(ctx, sfons_rgba(color.r, color.g, color.b, color.a));
  std::string shown;
  content = afterhours::drawable_text(fid, content, shown);

  // Rasterise glyphs at native DPI for crisp text on Retina displays.
  // We scale the fontstash size up by dpi_scale and draw in a coordinate
  // space that is 1/dpi_scale, so the resulting quads land at the correct
  // logical pixel position.
  float dpi = graphics::metal_detail::dpi_scale();
  fonsSetSpacing(ctx, (spacing - 1.f) * dpi);
  if (dpi > 1.01f) {
    float inv = 1.0f / dpi;
    fonsSetSize(ctx, font_size * dpi);
    sgl_push_matrix();
    sgl_scale(inv, inv, 1.0f);
    fonsDrawText(ctx, position.x * dpi, position.y * dpi, content, nullptr);
    sgl_pop_matrix();
  } else {
    fonsSetSize(ctx, font_size);
    fonsDrawText(ctx, position.x, position.y, content, nullptr);
  }
}

inline void draw_text(const char *content, const float x, const float y,
                      const float font_size, const Color color) {
  capture::record("text", RectangleType{x, y, 0.f, font_size}, color,
                  content ? content : "");
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  if (!ctx || graphics::metal_detail::g_active_font == FONS_INVALID)
    return;
  fonsSetFont(ctx, graphics::metal_detail::g_active_font);
  fonsSetAlign(ctx, FONS_ALIGN_LEFT | FONS_ALIGN_TOP);
  fonsSetColor(ctx, sfons_rgba(color.r, color.g, color.b, color.a));
  std::string shown;
  content = afterhours::drawable_text(graphics::metal_detail::g_active_font,
                                      content, shown);

  float dpi = graphics::metal_detail::dpi_scale();
  fonsSetSpacing(ctx, 0.f);
  if (dpi > 1.01f) {
    float inv = 1.0f / dpi;
    fonsSetSize(ctx, font_size * dpi);
    sgl_push_matrix();
    sgl_scale(inv, inv, 1.0f);
    fonsDrawText(ctx, x * dpi, y * dpi, content, nullptr);
    sgl_pop_matrix();
  } else {
    fonsSetSize(ctx, font_size);
    fonsDrawText(ctx, x, y, content, nullptr);
  }
}

inline void draw_rectangle(const RectangleType rect, const Color color) {
  // A user fragment program in shader mode runs on this quad, the way the
  // same two calls read on raylib. Only the rectangle: sokol_gl's other
  // geometry is its own shader's, and pretending otherwise would paint a
  // circle the app's program never saw.
  if (const std::uint32_t active = graphics::metal_detail::g_active_shader_id) {
    auto it = graphics::metal_detail::g_shaders.find(active);
    if (it != graphics::metal_detail::g_shaders.end() && it->second.user()) {
      graphics::ShaderType shader{active};
      draw_shader_rect(shader, rect, color);
      return;
    }
  }
  capture::record("rectangle", rect, color);
  sgl_begin_quads();
  metal_draw_detail::set_color(color);
  sgl_v2f(rect.x, rect.y);
  sgl_v2f(rect.x + rect.width, rect.y);
  sgl_v2f(rect.x + rect.width, rect.y + rect.height);
  sgl_v2f(rect.x, rect.y + rect.height);
  sgl_end();
}

namespace metal_draw_detail {
inline void fill_rect(const RectangleType rect, const Color color) {
  sgl_begin_quads();
  set_color(color);
  sgl_v2f(rect.x, rect.y);
  sgl_v2f(rect.x + rect.width, rect.y);
  sgl_v2f(rect.x + rect.width, rect.y + rect.height);
  sgl_v2f(rect.x, rect.y + rect.height);
  sgl_end();
}
}

inline void draw_rectangle_outline(const RectangleType rect, const Color color,
                                   const float thickness) {
  capture::record("rectangle_outline", rect, color);
  float x = rect.x, y = rect.y, w = rect.width, h = rect.height, t = thickness;
  metal_draw_detail::fill_rect(RectangleType{x, y, w, t}, color);
  metal_draw_detail::fill_rect(RectangleType{x, y + h - t, w, t}, color);
  metal_draw_detail::fill_rect(RectangleType{x, y + t, t, h - 2 * t}, color);
  metal_draw_detail::fill_rect(RectangleType{x + w - t, y + t, t, h - 2 * t}, color);
}

inline void draw_rectangle_outline(const RectangleType rect,
                                   const Color color) {
  draw_rectangle_outline(rect, color, 1.0f);
}

inline void draw_rectangle_rounded(
    const RectangleType rect, const float roundness, const int segments,
    const Color color,
    const std::bitset<4> corners = std::bitset<4>().set()) {
  capture::record("rectangle_rounded", rect, color);
  if (corners.none() || roundness <= 0.0f) {
    draw_rectangle(rect, color);
    return;
  }

  const float x = rect.x, y = rect.y, w = rect.width, h = rect.height;
  const float shorter = (w < h) ? w : h;
  float r = (shorter * 0.5f) * roundness;
  if (r > w * 0.5f)
    r = w * 0.5f;
  if (r > h * 0.5f)
    r = h * 0.5f;

  const int segs = (segments > 0) ? segments : 8;
  const float PI_HALF = PI * 0.5f;

  // Bit layout: 3=TL, 2=TR, 1=BL, 0=BR
  float rTL = corners.test(3) ? r : 0.0f;
  float rTR = corners.test(2) ? r : 0.0f;
  float rBL = corners.test(1) ? r : 0.0f;
  float rBR = corners.test(0) ? r : 0.0f;

  // Center of the rectangle for triangle fan
  float cx = x + w * 0.5f;
  float cy = y + h * 0.5f;

  metal_draw_detail::set_color(color);

  // Helper: emit a corner arc as triangles from center
  auto emit_corner_arc = [&](float cornerX, float cornerY, float radius,
                             float startAngle) {
    if (radius <= 0.0f) {
      // Emit nothing: the edge triangles already reach the corner point, so
      // the centre fan tiles it. A 2-vertex triangle here drew a diagonal
      // slice on any mixed round/sharp config.
      return;
    }
    for (int i = 0; i < segs; i++) {
      float a0 = startAngle +
                 PI_HALF * static_cast<float>(i) / static_cast<float>(segs);
      float a1 = startAngle +
                 PI_HALF * static_cast<float>(i + 1) / static_cast<float>(segs);
      sgl_begin_triangles();
      metal_draw_detail::set_color(color);
      sgl_v2f(cx, cy);
      sgl_v2f(cornerX + radius * cosf(a0), cornerY + radius * sinf(a0));
      sgl_v2f(cornerX + radius * cosf(a1), cornerY + radius * sinf(a1));
      sgl_end();
    }
  };

  // Build rounded rect as triangles from center to perimeter
  // Top-left corner arc (center at x+rTL, y+rTL), angles PI to 1.5*PI
  emit_corner_arc(x + rTL, y + rTL, rTL, PI);

  // Top edge: TL arc end -> TR arc start
  sgl_begin_triangles();
  metal_draw_detail::set_color(color);
  sgl_v2f(cx, cy);
  sgl_v2f(x + rTL, y);
  sgl_v2f(x + w - rTR, y);
  sgl_end();

  // Top-right corner arc (center at x+w-rTR, y+rTR), angles -PI/2 to 0
  emit_corner_arc(x + w - rTR, y + rTR, rTR, -PI_HALF);

  // Right edge: TR arc end -> BR arc start
  sgl_begin_triangles();
  metal_draw_detail::set_color(color);
  sgl_v2f(cx, cy);
  sgl_v2f(x + w, y + rTR);
  sgl_v2f(x + w, y + h - rBR);
  sgl_end();

  // Bottom-right corner arc (center at x+w-rBR, y+h-rBR), angles 0 to PI/2
  emit_corner_arc(x + w - rBR, y + h - rBR, rBR, 0.0f);

  // Bottom edge: BR arc end -> BL arc start
  sgl_begin_triangles();
  metal_draw_detail::set_color(color);
  sgl_v2f(cx, cy);
  sgl_v2f(x + w - rBR, y + h);
  sgl_v2f(x + rBL, y + h);
  sgl_end();

  // Bottom-left corner arc (center at x+rBL, y+h-rBL), angles PI/2 to PI
  emit_corner_arc(x + rBL, y + h - rBL, rBL, PI_HALF);

  // Left edge: BL arc end -> TL arc start
  sgl_begin_triangles();
  metal_draw_detail::set_color(color);
  sgl_v2f(cx, cy);
  sgl_v2f(x, y + h - rBL);
  sgl_v2f(x, y + rTL);
  sgl_end();
}

inline void
draw_rectangle_rounded_rotated(const RectangleType rect, const float roundness,
                               const int segments, const Color color,
                               const std::bitset<4> corners = std::bitset<4>().set(),
                               const float rotation = 0.f) {
  if (std::abs(rotation) >= 0.001f) {
    const float centerX = rect.x + rect.width * 0.5f;
    const float centerY = rect.y + rect.height * 0.5f;
    sgl_push_matrix();
    sgl_translate(centerX, centerY, 0.0f);
    sgl_rotate(sgl_rad(rotation), 0.0f, 0.0f, 1.0f);
    sgl_translate(-centerX, -centerY, 0.0f);
    draw_rectangle_rounded(rect, roundness, segments, color, corners);
    sgl_pop_matrix();
    return;
  }
  draw_rectangle_rounded(rect, roundness, segments, color, corners);
}

inline void draw_rectangle_rounded_lines(
    const RectangleType rect, const float roundness, const int segments,
    const Color color,
    const std::bitset<4> corners = std::bitset<4>().set()) {
  capture::record("rectangle_rounded_lines", rect, color);
  if (corners.none() || roundness <= 0.0f) {
    draw_rectangle_outline(rect, color);
    return;
  }

  const float x = rect.x, y = rect.y, w = rect.width, h = rect.height;
  const float shorter = (w < h) ? w : h;
  float r = (shorter * 0.5f) * roundness;
  if (r > w * 0.5f)
    r = w * 0.5f;
  if (r > h * 0.5f)
    r = h * 0.5f;

  const int segs = (segments > 0) ? segments : 8;
  const float PI_HALF = PI * 0.5f;

  float rTL = corners.test(3) ? r : 0.0f;
  float rTR = corners.test(2) ? r : 0.0f;
  float rBL = corners.test(1) ? r : 0.0f;
  float rBR = corners.test(0) ? r : 0.0f;

  sgl_begin_line_strip();
  metal_draw_detail::set_color(color);

  // Top edge (left to right)
  sgl_v2f(x + rTL, y);
  sgl_v2f(x + w - rTR, y);

  // Top-right arc
  for (int i = 0; i <= segs; i++) {
    float a =
        -PI_HALF + PI_HALF * static_cast<float>(i) / static_cast<float>(segs);
    sgl_v2f(x + w - rTR + rTR * cosf(a), y + rTR + rTR * sinf(a));
  }

  // Right edge
  sgl_v2f(x + w, y + h - rBR);

  // Bottom-right arc
  for (int i = 0; i <= segs; i++) {
    float a = PI_HALF * static_cast<float>(i) / static_cast<float>(segs);
    sgl_v2f(x + w - rBR + rBR * cosf(a), y + h - rBR + rBR * sinf(a));
  }

  // Bottom edge (right to left)
  sgl_v2f(x + rBL, y + h);

  // Bottom-left arc
  for (int i = 0; i <= segs; i++) {
    float a =
        PI_HALF + PI_HALF * static_cast<float>(i) / static_cast<float>(segs);
    sgl_v2f(x + rBL + rBL * cosf(a), y + h - rBL + rBL * sinf(a));
  }

  // Left edge
  sgl_v2f(x, y + rTL);

  // Top-left arc
  for (int i = 0; i <= segs; i++) {
    float a = PI +
              PI_HALF * static_cast<float>(i) / static_cast<float>(segs);
    sgl_v2f(x + rTL + rTL * cosf(a), y + rTL + rTL * sinf(a));
  }

  sgl_end();
}

inline void draw_rectangle_rounded_lines_ex(const RectangleType rect,
                                            const float roundness,
                                            const int segments,
                                            const float thickness,
                                            const Color color) {
  if (thickness <= 1.0f) {
    draw_rectangle_rounded_lines(rect, roundness, segments, color,
                                 std::bitset<4>().set());
    return;
  }
  const int layers = std::max(1, static_cast<int>(std::round(thickness)));
  for (int i = 0; i < layers; ++i) {
    const float inset = static_cast<float>(i);
    const RectangleType r{rect.x + inset, rect.y + inset,
                          std::max(0.0f, rect.width - 2.0f * inset),
                          std::max(0.0f, rect.height - 2.0f * inset)};
    if (r.width <= 0.0f || r.height <= 0.0f)
      break;
    draw_rectangle_rounded_lines(r, roundness, segments, color,
                                 std::bitset<4>().set());
  }
}

inline void draw_rectangle_gradient_v(const RectangleType rect, const Color top,
                                      const Color bottom) {
  capture::record_gradient(false, rect, top, bottom);
  sgl_begin_quads();
  sgl_c4b(top.r, top.g, top.b, top.a);
  sgl_v2f(rect.x, rect.y);
  sgl_v2f(rect.x + rect.width, rect.y);
  sgl_c4b(bottom.r, bottom.g, bottom.b, bottom.a);
  sgl_v2f(rect.x + rect.width, rect.y + rect.height);
  sgl_v2f(rect.x, rect.y + rect.height);
  sgl_end();
}

inline void draw_rectangle_gradient_h(const RectangleType rect,
                                      const Color left, const Color right) {
  capture::record_gradient(true, rect, left, right);
  sgl_begin_quads();
  sgl_c4b(left.r, left.g, left.b, left.a);
  sgl_v2f(rect.x, rect.y);
  sgl_v2f(rect.x, rect.y + rect.height);
  sgl_c4b(right.r, right.g, right.b, right.a);
  sgl_v2f(rect.x + rect.width, rect.y + rect.height);
  sgl_v2f(rect.x + rect.width, rect.y);
  sgl_end();
}

inline void draw_rectangle_gradient_ex(const RectangleType rect, const Color tl,
                                       const Color bl, const Color tr,
                                       const Color br) {
  sgl_begin_quads();
  sgl_c4b(tl.r, tl.g, tl.b, tl.a);
  sgl_v2f(rect.x, rect.y);
  sgl_c4b(bl.r, bl.g, bl.b, bl.a);
  sgl_v2f(rect.x, rect.y + rect.height);
  sgl_c4b(br.r, br.g, br.b, br.a);
  sgl_v2f(rect.x + rect.width, rect.y + rect.height);
  sgl_c4b(tr.r, tr.g, tr.b, tr.a);
  sgl_v2f(rect.x + rect.width, rect.y);
  sgl_end();
}

inline void draw_circle_gradient(int centerX, int centerY, float radius,
                                 Color inner, Color outer) {
  // The rim moves with the disc's, so a gradient laid over a filled circle
  // doesn't leave a crescent of the fill showing.
  const int SEGMENTS = arc::segments_for_radius(radius);
  const float cx = static_cast<float>(centerX);
  const float cy = static_cast<float>(centerY);
  sgl_begin_triangles();
  for (int i = 0; i < SEGMENTS; ++i) {
    const float a0 =
        static_cast<float>(i) * 2.0f * PI / static_cast<float>(SEGMENTS);
    const float a1 = static_cast<float>(i + 1) * 2.0f * PI /
                     static_cast<float>(SEGMENTS);
    sgl_c4b(inner.r, inner.g, inner.b, inner.a);
    sgl_v2f(cx, cy);
    sgl_c4b(outer.r, outer.g, outer.b, outer.a);
    sgl_v2f(cx + radius * std::cos(a0), cy + radius * std::sin(a0));
    sgl_v2f(cx + radius * std::cos(a1), cy + radius * std::sin(a1));
  }
  sgl_end();
}

// Draw a 9-slice (NPatch) texture stretched to fill dest. The corners (left,
// top, right, bottom pixel insets) stay fixed-size; the edges stretch along one
// axis and the center stretches both ways -> 9 textured quads. Matches raylib's
// DrawTextureNPatch with NPATCH_NINE_PATCH (source = full texture).
inline void draw_texture_npatch(const texture_manager::Texture tex,
                                const RectangleType dest, int left, int top,
                                int right, int bottom, const Color tint) {
  if (tex.view_id == 0 || tex.width <= 0.0f || tex.height <= 0.0f)
    return;

  const float tw = tex.width;
  const float th = tex.height;

  // Destination X seams: [x0 | x1 .. x2 | x3]; center = dest minus corners.
  const float dx0 = dest.x;
  const float dx1 = dest.x + static_cast<float>(left);
  const float dx2 = dest.x + dest.width - static_cast<float>(right);
  const float dx3 = dest.x + dest.width;
  const float dy0 = dest.y;
  const float dy1 = dest.y + static_cast<float>(top);
  const float dy2 = dest.y + dest.height - static_cast<float>(bottom);
  const float dy3 = dest.y + dest.height;

  // Source seams in UV space (full texture split by the same pixel insets).
  const float ux0 = 0.0f;
  const float ux1 = static_cast<float>(left) / tw;
  const float ux2 = (tw - static_cast<float>(right)) / tw;
  const float ux3 = 1.0f;
  const float uy0 = 0.0f;
  const float uy1 = static_cast<float>(top) / th;
  const float uy2 = (th - static_cast<float>(bottom)) / th;
  const float uy3 = 1.0f;

  const float dxs[4] = {dx0, dx1, dx2, dx3};
  const float dys[4] = {dy0, dy1, dy2, dy3};
  const float uxs[4] = {ux0, ux1, ux2, ux3};
  const float uys[4] = {uy0, uy1, uy2, uy3};

  sg_view tv = {tex.view_id};
  sg_sampler smp = {tex.sampler_id};

  sgl_enable_texture();
  sgl_texture(tv, smp);
  sgl_begin_quads();
  sgl_c4b(tint.r, tint.g, tint.b, tint.a);
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 3; ++col) {
      const float x0 = dxs[col], x1 = dxs[col + 1];
      const float y0 = dys[row], y1 = dys[row + 1];
      const float u0 = uxs[col], u1 = uxs[col + 1];
      const float v0 = uys[row], v1 = uys[row + 1];
      sgl_v2f_t2f(x0, y0, u0, v0);
      sgl_v2f_t2f(x1, y0, u1, v0);
      sgl_v2f_t2f(x1, y1, u1, v1);
      sgl_v2f_t2f(x0, y1, u0, v1);
    }
  }
  sgl_end();
  sgl_disable_texture();
}

// Draw a ring segment (annular sector) between innerRadius and outerRadius,
// sweeping from startAngle to endAngle (degrees). Matches raylib's DrawRing:
// filled with a quad strip between the two radii.
inline void draw_ring_segment(float centerX, float centerY, float innerRadius,
                              float outerRadius, float startAngle,
                              float endAngle, int segments, Color color) {
  if (startAngle == endAngle)
    return;

  // Ensure outer >= inner (raylib swaps if reversed).
  if (outerRadius < innerRadius) {
    float tmp = outerRadius;
    outerRadius = innerRadius;
    innerRadius = tmp;
  }
  if (outerRadius <= 0.0f)
    outerRadius = 0.1f;

  // Normalise so we always sweep from the smaller to the larger angle.
  if (endAngle < startAngle) {
    float tmp = startAngle;
    startAngle = endAngle;
    endAngle = tmp;
  }

  // "You pick" is segments < 4. The shared count replaces the raylib
  // heuristic this used to copy, which divided its own answer by two and so
  // gave a full ring 15 chords at r=100 and 31 at r=400 -- coarser than the
  // 32 a filled circle got, so a disc and the ring around it disagreed about
  // where the rim was. An explicit count still means exactly that count.
  if (segments < 4)
    segments = arc::segments_for_sweep(outerRadius, endAngle - startAngle);

  // Special case: a degenerate inner radius makes this a circle sector.
  const float stepLength =
      (endAngle - startAngle) / static_cast<float>(segments);
  float angle = startAngle;

  metal_draw_detail::set_color(color);
  sgl_begin_triangles();
  for (int i = 0; i < segments; i++) {
    const float a0 = DEG2RAD * angle;
    const float a1 = DEG2RAD * (angle + stepLength);

    const float outerX0 = centerX + cosf(a0) * outerRadius;
    const float outerY0 = centerY + sinf(a0) * outerRadius;
    const float outerX1 = centerX + cosf(a1) * outerRadius;
    const float outerY1 = centerY + sinf(a1) * outerRadius;
    const float innerX0 = centerX + cosf(a0) * innerRadius;
    const float innerY0 = centerY + sinf(a0) * innerRadius;
    const float innerX1 = centerX + cosf(a1) * innerRadius;
    const float innerY1 = centerY + sinf(a1) * innerRadius;

    // Two triangles form the quad between the inner and outer arc for this
    // segment (winding matches raylib's DrawRing).
    sgl_v2f(outerX0, outerY0);
    sgl_v2f(innerX0, innerY0);
    sgl_v2f(innerX1, innerY1);

    sgl_v2f(outerX0, outerY0);
    sgl_v2f(innerX1, innerY1);
    sgl_v2f(outerX1, outerY1);

    angle += stepLength;
  }
  sgl_end();
}

// Draw a full ring (circle with a hole) — a ring segment sweeping 0..360.
inline void draw_ring(float centerX, float centerY, float innerRadius,
                      float outerRadius, int segments, Color color) {
  draw_ring_segment(centerX, centerY, innerRadius, outerRadius, 0.0f, 360.0f,
                    segments, color);
}

// Draw a ring outline: outer arc, inner arc, and the two end caps.
inline void draw_ring_lines(float centerX, float centerY, float innerRadius,
                            float outerRadius, float startAngle,
                            float endAngle, int segments, Color color) {
  capture::record("ring_lines",
                  RectangleType{centerX - outerRadius, centerY - outerRadius,
                                2 * outerRadius, 2 * outerRadius},
                  color, "");
  if (startAngle == endAngle)
    return;
  if (outerRadius < innerRadius) {
    float tmp = outerRadius;
    outerRadius = innerRadius;
    innerRadius = tmp;
  }
  if (endAngle < startAngle) {
    float tmp = startAngle;
    startAngle = endAngle;
    endAngle = tmp;
  }
  if (segments < 4)
    segments = arc::segments_for_sweep(outerRadius, endAngle - startAngle);
  const float step = (endAngle - startAngle) / static_cast<float>(segments);
  metal_draw_detail::set_color(color);
  for (int ring = 0; ring < 2; ring++) {
    const float r = ring == 0 ? outerRadius : innerRadius;
    sgl_begin_line_strip();
    for (int i = 0; i <= segments; i++) {
      const float a = DEG2RAD * (startAngle + step * static_cast<float>(i));
      sgl_v2f(centerX + cosf(a) * r, centerY + sinf(a) * r);
    }
    sgl_end();
  }
  sgl_begin_lines();
  for (float deg : {startAngle, endAngle}) {
    const float a = DEG2RAD * deg;
    sgl_v2f(centerX + cosf(a) * innerRadius, centerY + sinf(a) * innerRadius);
    sgl_v2f(centerX + cosf(a) * outerRadius, centerY + sinf(a) * outerRadius);
  }
  sgl_end();
}

// Draw a rectangle rotated about `origin` (relative to rect's top-left).
inline void draw_rectangle_pro(const RectangleType rect,
                               const Vector2Type origin, const float rotation,
                               const Color color) {
  const float rad = rotation * DEG2RAD;
  const float c = std::cos(rad), s = std::sin(rad);
  const Vector2Type local[4] = {{0.f, 0.f},
                                {rect.width, 0.f},
                                {rect.width, rect.height},
                                {0.f, rect.height}};
  Vector2Type pts[4];
  float min_x = 1e30f, min_y = 1e30f, max_x = -1e30f, max_y = -1e30f;
  for (int i = 0; i < 4; i++) {
    const float dx = local[i].x - origin.x, dy = local[i].y - origin.y;
    pts[i] = Vector2Type{rect.x + origin.x + dx * c - dy * s,
                         rect.y + origin.y + dx * s + dy * c};
    min_x = std::min(min_x, pts[i].x);
    min_y = std::min(min_y, pts[i].y);
    max_x = std::max(max_x, pts[i].x);
    max_y = std::max(max_y, pts[i].y);
  }
  capture::record("rectangle_pro",
                  RectangleType{min_x, min_y, max_x - min_x, max_y - min_y},
                  color, "");
  sgl_begin_triangles();
  metal_draw_detail::set_color(color);
  sgl_v2f(pts[0].x, pts[0].y);
  sgl_v2f(pts[1].x, pts[1].y);
  sgl_v2f(pts[2].x, pts[2].y);
  sgl_v2f(pts[0].x, pts[0].y);
  sgl_v2f(pts[2].x, pts[2].y);
  sgl_v2f(pts[3].x, pts[3].y);
  sgl_end();
}

// Draw text rotated about `origin` (relative to position), clockwise degrees.
inline void draw_text_pro(const afterhours::Font font, const char *content,
                          const Vector2Type position,
                          const Vector2Type origin, const float rotation,
                          const float font_size, const float spacing,
                          const Color color) {
  capture::record("text", RectangleType{position.x, position.y, 0.f, font_size},
                  color, content ? content : "");
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  if (!ctx)
    return;
  int fid = (font.id != FONS_INVALID) ? font.id
                                      : graphics::metal_detail::g_active_font;
  if (fid == FONS_INVALID)
    return;
  fonsSetFont(ctx, fid);
  fonsSetAlign(ctx, FONS_ALIGN_LEFT | FONS_ALIGN_TOP);
  fonsSetColor(ctx, sfons_rgba(color.r, color.g, color.b, color.a));
  std::string shown;
  content = afterhours::drawable_text(fid, content, shown);
  float dpi = graphics::metal_detail::dpi_scale();
  fonsSetSpacing(ctx, (spacing - 1.f) * dpi);
  sgl_push_matrix();
  sgl_translate(position.x, position.y, 0.0f);
  // Screen-space clockwise (raylib convention): in the y-down ortho a
  // positive z-rotation already turns +x toward +y, so no negation.
  sgl_rotate(rotation, 0.0f, 0.0f, 1.0f);
  if (dpi > 1.01f) {
    float inv = 1.0f / dpi;
    fonsSetSize(ctx, font_size * dpi);
    sgl_scale(inv, inv, 1.0f);
    fonsDrawText(ctx, -origin.x * dpi, -origin.y * dpi, content, nullptr);
  } else {
    fonsSetSize(ctx, font_size);
    fonsDrawText(ctx, -origin.x, -origin.y, content, nullptr);
  }
  sgl_pop_matrix();
}

// sokol has no rlSetBlendMode, so each mode is its own pipeline. Skipped when
namespace detail_lowlevel {
void apply_state_pipeline();
sgl_pipeline current_blend_pipeline();
} // namespace detail_lowlevel

// already active: a pipeline swap breaks the batch.
inline void apply_blend_separate(const blend::Separate &separate) {
  (void)separate;
  graphics::metal_detail::ensure_sokol_gl_and_fonts();
  sgl_load_pipeline(detail_lowlevel::current_blend_pipeline());
}

inline void set_blend_mode(blend::Mode mode) {
  if (mode == blend::Mode::CustomSeparate) {
    if (mode == blend::detail::current_mode())
      return;
    const blend::Separate separate = blend::detail::current_separate();
    blend::detail::current_mode() = mode;
    blend::detail::transition_count()++;
    apply_blend_separate(separate);
    return;
  }
  graphics::metal_detail::ensure_sokol_gl_and_fonts();
  if (mode == blend::detail::current_mode())
    return;
  blend::detail::current_mode() = mode;
  blend::detail::transition_count()++;
  sgl_load_pipeline(detail_lowlevel::current_blend_pipeline());
}

inline void set_blend_mode_separate(const blend::Separate &separate) {
  if (blend::detail::current_mode() == blend::Mode::CustomSeparate &&
      blend::detail::current_separate() == separate)
    return;
  blend::detail::current_separate() = separate;
  blend::detail::current_mode() = blend::Mode::CustomSeparate;
  blend::detail::transition_count()++;
  apply_blend_separate(separate);
}

struct blend_scope {
  blend::Mode previous;
  blend::Separate previous_separate;
  explicit blend_scope(blend::Mode mode)
      : previous(blend::current()),
        previous_separate(blend::current_separate()) {
    set_blend_mode(mode);
  }
  ~blend_scope() {
    if (previous == blend::Mode::CustomSeparate)
      set_blend_mode_separate(previous_separate);
    else
      set_blend_mode(previous);
  }
  blend_scope(const blend_scope &) = delete;
  blend_scope &operator=(const blend_scope &) = delete;
};

// raylib-style begin/end pair over set_blend_mode (blend_scope is the
// RAII form; prefer it). end restores Alpha.
inline void begin_blend_mode(blend::Mode mode) { set_blend_mode(mode); }
inline void end_blend_mode() { set_blend_mode(blend::Mode::Alpha); }

struct blend_separate_scope {
  blend::Mode previous;
  blend::Separate previous_separate;
  explicit blend_separate_scope(const blend::Separate &separate)
      : previous(blend::current()),
        previous_separate(blend::current_separate()) {
    set_blend_mode_separate(separate);
  }
  ~blend_separate_scope() {
    if (previous == blend::Mode::CustomSeparate)
      set_blend_mode_separate(previous_separate);
    else
      set_blend_mode(previous);
  }
  blend_separate_scope(const blend_separate_scope &) = delete;
  blend_separate_scope &operator=(const blend_separate_scope &) = delete;
};

inline void begin_shader_mode(graphics::ShaderType &shader) { graphics::begin_shader_mode(shader); }
inline void end_shader_mode() { graphics::end_shader_mode(); }

// Stack of active render targets so texture modes can nest: ending an inner
// mode resumes the outer pass (LOAD preserves what it already drew). A frame
// holds a pointer to the caller's render texture plus the color view that
// was activated for it: a by-value copy taken before activation goes stale
// (activation writes sgl_ctx_id back into the caller's rt, and a resize or
// unload replaces its ids), so resume re-reads the rt and drops the frame if
// its identity changed instead of binding destroyed views. `scissor` and
// `camera_depth` snapshot the suspended frame's state; `push_ctx_id` records
// which sgl context the modelview push at this frame's begin landed on, so
// resume pops exactly the pushes that stack holds.
struct TextureModeFrame {
  graphics::RenderTextureType *rt;
  std::uint32_t color_view_id;
  std::uint32_t sgl_ctx_id = 0;
  std::uint32_t push_ctx_id = 0;
  std::optional<std::array<int, 4>> scissor;
  int camera_depth = 0;
  std::vector<Transform2D> direct_transforms;
};

inline std::vector<TextureModeFrame> &texture_mode_stack() {
  static std::vector<TextureModeFrame> stack;
  return stack;
}

// The scissor rect begin_scissor_mode last set, in logical coords; empty
// means the full target. Tracked so a suspended texture frame can restore
// its scissor on resume (a fresh pass starts with a full scissor).
inline std::optional<std::array<int, 4>> &current_scissor() {
  return draw_transform_detail::scissor();
}

inline float current_target_scale();

inline void begin_scissor_mode(int x, int y, int w, int h) {
  current_scissor() = std::array<int, 4>{x, y, w, h};
  // Framebuffer pixels: the DPI in a window, and the detour's own scale
  // and origin inside one (draw_transform.h).
  const auto transform = draw_transform_detail::current();
  const float scale = current_target_scale();
  if (!transform.active) {
    const auto t = graphics::detail::scissor_transform();
    const float x0 = (x * t.scale + t.translate_x) * scale;
    const float y0 = (y * t.scale + t.translate_y) * scale;
    const float x1 = ((x + w) * t.scale + t.translate_x) * scale;
    const float y1 = ((y + h) * t.scale + t.translate_y) * scale;
    // Direct draws beside sokol_gl's list need the same physical rect.
    graphics::metal_detail::g_pass_scissor = std::array<int, 4>{
        static_cast<int>(std::floor(std::min(x0, x1))),
        static_cast<int>(std::floor(std::min(y0, y1))),
        static_cast<int>(std::ceil(std::abs(x1 - x0))),
        static_cast<int>(std::ceil(std::abs(y1 - y0)))};
  } else {
    graphics::metal_detail::g_pass_scissor = std::array<int, 4>{
        static_cast<int>(std::floor((x + transform.x) * scale)),
        static_cast<int>(std::floor((y + transform.y) * scale)),
        static_cast<int>(std::ceil(static_cast<float>(w) * scale)),
        static_cast<int>(std::ceil(static_cast<float>(h) * scale))};
  }
  const auto &rect = *graphics::metal_detail::g_pass_scissor;
  sgl_scissor_rect(rect[0], rect[1], rect[2], rect[3], true);
}

// Draw absolute content into an offscreen target at another origin and
// scale, scissor included. The matrix does the geometry; the state above
// does the scissor.
inline void push_draw_transform(float scale, float x, float y) {
  draw_transform_detail::stack().push_back({scale, x, y, true});
  sgl_matrix_mode_modelview();
  sgl_push_matrix();
  sgl_scale(scale, scale, 1.f);
  sgl_translate(x, y, 0.f);
  graphics::metal_detail::push_direct_transform(
      Transform2D::scaling(scale, scale) * Transform2D::translation(x, y));
}
inline void pop_draw_transform() {
  if (!draw_transform_detail::stack().empty())
    draw_transform_detail::stack().pop_back();
  sgl_matrix_mode_modelview();
  sgl_pop_matrix();
  graphics::metal_detail::pop_direct_transform();
}

// The texture-mode stack pushes and pops the modelview, so a resumed
// target still has its transform.
inline void resume_draw_transform() {}

// Device pixels per logical one where drawing is going right now, so an
// offscreen detour can be made at the resolution it will be shown at.
inline float current_target_scale() {
  const auto transform = draw_transform_detail::current();
  if (transform.active)
    return transform.scale;
  const auto &stack = texture_mode_stack();
  if (!stack.empty() && stack.back().rt) {
    const auto &rt = *stack.back().rt;
    return rt.logical_width > 0.f
               ? static_cast<float>(rt.width) / rt.logical_width
               : static_cast<float>(std::max(1, rt.scale));
  }
  return graphics::metal_detail::dpi_scale();
}

inline void end_scissor_mode() {
  current_scissor().reset();
  graphics::metal_detail::g_pass_scissor.reset();
  // Reset scissor to the full target: the active render texture in texture
  // mode (which may be larger than the screen), else the screen.
  const auto &stack = texture_mode_stack();
  if (graphics::metal_detail::g_in_texture_mode && !stack.empty() &&
      stack.back().rt && stack.back().rt->color_view_id != 0) {
    sgl_scissor_rect(0, 0, stack.back().rt->width, stack.back().rt->height,
                     true);
    return;
  }
  sgl_scissor_rect(0, 0, graphics::metal_detail::screen_w(),
                   graphics::metal_detail::screen_h(), true);
}

inline void push_rotation(float centerX, float centerY, float rotation) {
  sgl_matrix_mode_modelview();
  sgl_push_matrix();
  if (std::abs(rotation) >= 0.001f) {
    sgl_translate(centerX, centerY, 0.0f);
    sgl_rotate(sgl_rad(rotation), 0.0f, 0.0f, 1.0f);
    sgl_translate(-centerX, -centerY, 0.0f);
  }
  graphics::metal_detail::push_direct_transform(
      std::abs(rotation) >= 0.001f
          ? Transform2D::about({centerX, centerY},
                               Transform2D::rotation_deg(rotation))
          : Transform2D{});
}

inline void pop_rotation() {
  sgl_matrix_mode_modelview();
  sgl_pop_matrix();
  graphics::metal_detail::pop_direct_transform();
}

namespace detail {
inline void push_world_transform(Vector2Type offset, Vector2Type target,
                                 float zoom) {
  sgl_matrix_mode_modelview();
  sgl_push_matrix();
  sgl_translate(offset.x, offset.y, 0.f);
  sgl_scale(zoom, zoom, 1.f);
  sgl_translate(-target.x, -target.y, 0.f);
  graphics::metal_detail::push_direct_transform(
      Transform2D::translation(offset.x, offset.y) *
      Transform2D::scaling(zoom, zoom) *
      Transform2D::translation(-target.x, -target.y));
}
inline void pop_world_transform() {
  sgl_matrix_mode_modelview();
  sgl_pop_matrix();
  graphics::metal_detail::pop_direct_transform();
}
} // namespace detail
// Push a whole 2D transform into sokol_gl's modelview, which the GPU
// applies, so a projective matrix divides by w here as it should.
inline bool clip_masks_supported() { return false; }

inline void push_transform(const Transform2D &t,
                           std::span<const ClipMask> = {}) {
  detail_transform::push(t);
  sgl_matrix_mode_modelview();
  sgl_push_matrix();
  const MatrixType m = t.to_matrix();
  const float matf[16] = {m.m0, m.m1, m.m2,  m.m3,  m.m4,  m.m5,
                          m.m6, m.m7, m.m8,  m.m9,  m.m10, m.m11,
                          m.m12, m.m13, m.m14, m.m15};
  sgl_mult_matrix(matf);
  graphics::metal_detail::push_direct_transform(t);
}
inline void pop_transform() {
  detail_transform::pop();
  sgl_matrix_mode_modelview();
  sgl_pop_matrix();
  graphics::metal_detail::pop_direct_transform();
}

inline void draw_line(int x1, int y1, int x2, int y2, Color color) {
  sgl_begin_lines();
  metal_draw_detail::set_color(color);
  sgl_v2f(static_cast<float>(x1), static_cast<float>(y1));
  sgl_v2f(static_cast<float>(x2), static_cast<float>(y2));
  sgl_end();
}

inline void draw_line_ex(Vector2Type start, Vector2Type end, float thickness,
                         Color color) {
  capture::record("line", RectangleType{start.x, start.y, end.x - start.x, end.y - start.y}, color, "");
  const float dx = end.x - start.x;
  const float dy = end.y - start.y;
  const float len = std::sqrt(dx * dx + dy * dy);
  if (len <= 0.0001f) {
    draw_circle_v(start, std::max(0.5f, thickness * 0.5f), color);
    return;
  }

  if (thickness <= 1.0f) {
    sgl_begin_lines();
    metal_draw_detail::set_color(color);
    sgl_v2f(start.x, start.y);
    sgl_v2f(end.x, end.y);
    sgl_end();
    return;
  }

  const float half = thickness * 0.5f;
  const float nx = -dy / len;
  const float ny = dx / len;
  const float ox = nx * half;
  const float oy = ny * half;

  const float ax = start.x + ox;
  const float ay = start.y + oy;
  const float bx = end.x + ox;
  const float by = end.y + oy;
  const float cx = end.x - ox;
  const float cy = end.y - oy;
  const float dx2 = start.x - ox;
  const float dy2 = start.y - oy;

  sgl_begin_quads();
  metal_draw_detail::set_color(color);
  sgl_v2f(ax, ay);
  sgl_v2f(bx, by);
  sgl_v2f(cx, cy);
  sgl_v2f(dx2, dy2);
  sgl_end();
}

inline void draw_line_strip(Vector2Type *points, int point_count, Color color) {
  if (point_count < 2)
    return;
  sgl_begin_line_strip();
  metal_draw_detail::set_color(color);
  for (int i = 0; i < point_count; i++) {
    sgl_v2f(points[i].x, points[i].y);
  }
  sgl_end();
}

inline bool check_collision_point_line(Vector2Type point, Vector2Type p1,
                                       Vector2Type p2, float threshold) {
  const float vx = p2.x - p1.x;
  const float vy = p2.y - p1.y;
  const float len_sq = vx * vx + vy * vy;
  if (len_sq <= 1e-8f) {
    const float dx = point.x - p1.x;
    const float dy = point.y - p1.y;
    return (dx * dx + dy * dy) < (threshold * threshold);
  }

  float t = ((point.x - p1.x) * vx + (point.y - p1.y) * vy) / len_sq;
  if (t < 0.0f)
    t = 0.0f;
  if (t > 1.0f)
    t = 1.0f;

  const float proj_x = p1.x + t * vx;
  const float proj_y = p1.y + t * vy;
  const float dx = point.x - proj_x;
  const float dy = point.y - proj_y;
  // Strict < matches raylib's CheckCollisionPointLine boundary.
  return (dx * dx + dy * dy) < (threshold * threshold);
}

inline bool check_collision_recs(RectangleType a, RectangleType b) {
  return (a.x < b.x + b.width) && (a.x + a.width > b.x) &&
         (a.y < b.y + b.height) && (a.y + a.height > b.y);
}

inline RectangleType get_collision_rec(RectangleType a, RectangleType b) {
  if (!check_collision_recs(a, b))
    return RectangleType{0, 0, 0, 0};
  const float x1 = std::max(a.x, b.x);
  const float y1 = std::max(a.y, b.y);
  const float x2 = std::min(a.x + a.width, b.x + b.width);
  const float y2 = std::min(a.y + a.height, b.y + b.height);
  return RectangleType{x1, y1, x2 - x1, y2 - y1};
}

// 32 chords up to about r=52, more past that: see arc_segments.h. A fixed 32
// put the rim nearly a pixel inside the true circle at r=200 and two pixels
// inside at r=400, which is a visible flat on any big disc.
inline void draw_circle_filled(float cx, float cy, float radius,
                               Color color) {
  const int SEGMENTS = arc::segments_for_radius(radius);
  sgl_begin_triangle_strip();
  metal_draw_detail::set_color(color);
  for (int i = 0; i <= SEGMENTS; i++) {
    float angle = static_cast<float>(i) * 2.0f * PI /
                  static_cast<float>(SEGMENTS);
    sgl_v2f(cx, cy);
    sgl_v2f(cx + radius * cosf(angle), cy + radius * sinf(angle));
  }
  sgl_end();
}

inline void draw_circle(int centerX, int centerY, float radius, Color color) {
  draw_circle_filled(static_cast<float>(centerX),
                     static_cast<float>(centerY), radius, color);
}

inline void draw_circle_v(Vector2Type center, float radius, Color color) {
  capture::record("circle", RectangleType{center.x - radius, center.y - radius, 2 * radius, 2 * radius}, color, "");
  draw_circle_filled(center.x, center.y, radius, color);
}

inline void draw_circle_lines(int centerX, int centerY, float radius,
                              Color color) {
  const int SEGMENTS = arc::segments_for_radius(radius);
  sgl_begin_line_strip();
  metal_draw_detail::set_color(color);
  float cx = static_cast<float>(centerX);
  float cy = static_cast<float>(centerY);
  for (int i = 0; i <= SEGMENTS; i++) {
    float angle = static_cast<float>(i) * 2.0f * PI /
                  static_cast<float>(SEGMENTS);
    sgl_v2f(cx + radius * cosf(angle), cy + radius * sinf(angle));
  }
  sgl_end();
}

inline void draw_circle_lines_v(Vector2Type center, float radius,
                                Color color) {
  capture::record("circle_lines",
                  RectangleType{center.x - radius, center.y - radius,
                                2 * radius, 2 * radius},
                  color, "");
  const int SEGMENTS = arc::segments_for_radius(radius);
  sgl_begin_line_strip();
  metal_draw_detail::set_color(color);
  for (int i = 0; i <= SEGMENTS; i++) {
    float angle = static_cast<float>(i) * 2.0f * PI /
                  static_cast<float>(SEGMENTS);
    sgl_v2f(center.x + radius * cosf(angle), center.y + radius * sinf(angle));
  }
  sgl_end();
}

// Draw a filled circle sector (pie slice) from startAngle to endAngle
// (degrees), as a triangle fan from the center. Matches raylib.
inline void draw_circle_sector(Vector2Type center, float radius,
                               float startAngle, float endAngle, int segments,
                               Color color) {
  if (startAngle == endAngle)
    return; // zero sweep: nothing to draw (matches draw_ring_segment; also
            // avoids a 0/0 = NaN stepLength when segments is 0)
  if (radius <= 0.0f)
    radius = 0.1f;

  // Sweep from smaller to larger angle.
  if (endAngle < startAngle) {
    float tmp = startAngle;
    startAngle = endAngle;
    endAngle = tmp;
  }

  // Below one chord per quadrant the caller isn't asking for a polygon, so
  // pick for them at the shared density. Raylib keeps that threshold and
  // then uses its own coarser heuristic; sharing ours is what keeps a sector
  // and a disc of the same radius on the same rim.
  const int minSegments =
      static_cast<int>(ceilf((endAngle - startAngle) / 90.0f));
  if (segments < minSegments)
    segments = std::max(minSegments,
                        arc::segments_for_sweep(radius, endAngle - startAngle));

  const float stepLength =
      (endAngle - startAngle) / static_cast<float>(segments);
  float angle = startAngle;

  metal_draw_detail::set_color(color);
  sgl_begin_triangles();
  for (int i = 0; i < segments; i++) {
    const float a0 = DEG2RAD * angle;
    const float a1 = DEG2RAD * (angle + stepLength);
    sgl_v2f(center.x, center.y);
    sgl_v2f(center.x + cosf(a1) * radius, center.y + sinf(a1) * radius);
    sgl_v2f(center.x + cosf(a0) * radius, center.y + sinf(a0) * radius);
    angle += stepLength;
  }
  sgl_end();
}
// Draw the outline of a circle sector: the two radii plus the arc.
inline void draw_circle_sector_lines(Vector2Type center, float radius,
                                     float startAngle, float endAngle,
                                     int segments, Color color) {
  if (startAngle == endAngle)
    return; // zero sweep: nothing to draw (matches draw_ring_segment; also
            // avoids a 0/0 = NaN stepLength when segments is 0)
  if (radius <= 0.0f)
    radius = 0.1f;

  if (endAngle < startAngle) {
    float tmp = startAngle;
    startAngle = endAngle;
    endAngle = tmp;
  }

  // Below one chord per quadrant the caller isn't asking for a polygon, so
  // pick for them at the shared density. Raylib keeps that threshold and
  // then uses its own coarser heuristic; sharing ours is what keeps a sector
  // and a disc of the same radius on the same rim.
  const int minSegments =
      static_cast<int>(ceilf((endAngle - startAngle) / 90.0f));
  if (segments < minSegments)
    segments = std::max(minSegments,
                        arc::segments_for_sweep(radius, endAngle - startAngle));

  // Draw the cap lines to the center only when the sector is not a full
  // circle (matches raylib's showCapLines behaviour).
  const bool showCapLines = (endAngle - startAngle) < 360.0f;
  const float stepLength =
      (endAngle - startAngle) / static_cast<float>(segments);
  float angle = startAngle;

  metal_draw_detail::set_color(color);
  sgl_begin_line_strip();
  if (showCapLines)
    sgl_v2f(center.x, center.y);
  for (int i = 0; i <= segments; i++) {
    const float a = DEG2RAD * angle;
    sgl_v2f(center.x + cosf(a) * radius, center.y + sinf(a) * radius);
    angle += stepLength;
  }
  if (showCapLines)
    sgl_v2f(center.x, center.y);
  sgl_end();
}
// Draw a filled ellipse as a triangle fan (a circle scaled per-axis).
inline void draw_ellipse(int centerX, int centerY, float radiusH,
                         float radiusV, Color color) {
  const int SEGMENTS =
      arc::segments_for_radius(std::max(radiusH, radiusV));
  const float cx = static_cast<float>(centerX);
  const float cy = static_cast<float>(centerY);
  metal_draw_detail::set_color(color);
  sgl_begin_triangles();
  for (int i = 0; i < SEGMENTS; i++) {
    const float a0 = static_cast<float>(i) * 2.0f * PI /
                     static_cast<float>(SEGMENTS);
    const float a1 = static_cast<float>(i + 1) * 2.0f * PI /
                     static_cast<float>(SEGMENTS);
    sgl_v2f(cx, cy);
    sgl_v2f(cx + cosf(a1) * radiusH, cy + sinf(a1) * radiusV);
    sgl_v2f(cx + cosf(a0) * radiusH, cy + sinf(a0) * radiusV);
  }
  sgl_end();
}
// Draw the outline of an ellipse as a closed line loop.
inline void draw_ellipse_lines(int centerX, int centerY, float radiusH,
                               float radiusV, Color color) {
  const int SEGMENTS =
      arc::segments_for_radius(std::max(radiusH, radiusV));
  const float cx = static_cast<float>(centerX);
  const float cy = static_cast<float>(centerY);
  metal_draw_detail::set_color(color);
  sgl_begin_line_strip();
  for (int i = 0; i <= SEGMENTS; i++) {
    const float a = static_cast<float>(i) * 2.0f * PI /
                    static_cast<float>(SEGMENTS);
    sgl_v2f(cx + cosf(a) * radiusH, cy + sinf(a) * radiusV);
  }
  sgl_end();
}

inline void draw_texture_pro(TextureType tex, RectangleType src, RectangleType dest,
                             Vector2Type origin, float rotation, Color tint,
                             int filter = -1);
inline void draw_quad(const Vector2Type (&p)[4], Color color) {
  const float min_x = std::min({p[0].x, p[1].x, p[2].x, p[3].x}), max_x = std::max({p[0].x, p[1].x, p[2].x, p[3].x});
  const float min_y = std::min({p[0].y, p[1].y, p[2].y, p[3].y}), max_y = std::max({p[0].y, p[1].y, p[2].y, p[3].y});
  capture::record("quad", RectangleType{min_x, min_y, max_x - min_x, max_y - min_y}, color, "");
  draw_rectangle(RectangleType{min_x, min_y, max_x - min_x, max_y - min_y}, color);
}

inline void draw_texture_quad(TextureType tex, const Vector2Type (&p)[4], Color tint) {
  const float min_x = std::min({p[0].x, p[1].x, p[2].x, p[3].x}), max_x = std::max({p[0].x, p[1].x, p[2].x, p[3].x});
  const float min_y = std::min({p[0].y, p[1].y, p[2].y, p[3].y}), max_y = std::max({p[0].y, p[1].y, p[2].y, p[3].y});
  capture::record("texture_quad", RectangleType{min_x, min_y, max_x - min_x, max_y - min_y}, tint, "");
  draw_texture_pro(tex, RectangleType{0.f, 0.f, float(tex.width), float(tex.height)},
                   RectangleType{min_x, min_y, max_x - min_x, max_y - min_y}, Vector2Type{0.f, 0.f}, 0.f, tint);
}

inline void draw_triangle(Vector2Type v1, Vector2Type v2, Vector2Type v3,
                          Color color) {
  const float min_x = std::min({v1.x, v2.x, v3.x}), max_x = std::max({v1.x, v2.x, v3.x});
  const float min_y = std::min({v1.y, v2.y, v3.y}), max_y = std::max({v1.y, v2.y, v3.y});
  capture::record("triangle", RectangleType{min_x, min_y, max_x - min_x, max_y - min_y}, color, "");
  sgl_begin_triangles();
  metal_draw_detail::set_color(color);
  sgl_v2f(v1.x, v1.y);
  sgl_v2f(v2.x, v2.y);
  sgl_v2f(v3.x, v3.y);
  sgl_end();
}

inline void draw_triangle_lines(Vector2Type v1, Vector2Type v2, Vector2Type v3,
                                Color color) {
  sgl_begin_line_strip();
  metal_draw_detail::set_color(color);
  sgl_v2f(v1.x, v1.y);
  sgl_v2f(v2.x, v2.y);
  sgl_v2f(v3.x, v3.y);
  sgl_v2f(v1.x, v1.y);
  sgl_end();
}

namespace detail {
// Triangles with a colour per vertex, for the shared rounded-gradient
// tessellation. The caller records the shape once, so nothing here reaches
// capture.
inline void draw_vertex_colored_triangles(const Vector2Type *points,
                                          const Color *colors, size_t count) {
  if (count < 3)
    return;
  sgl_begin_triangles();
  for (size_t i = 0; i < count; ++i) {
    metal_draw_detail::set_color(colors[i]);
    sgl_v2f(points[i].x, points[i].y);
  }
  sgl_end();
}
} // namespace detail

// Draw a filled regular polygon (triangle fan from center). rotation in
// degrees. Matches raylib's DrawPoly.
inline void draw_poly(Vector2Type center, int sides, float radius,
                      float rotation, Color color) {
  if (sides < 3)
    sides = 3;

  const float centralAngleStep = 360.0f / static_cast<float>(sides);
  float centralAngle = rotation;

  metal_draw_detail::set_color(color);
  sgl_begin_triangles();
  for (int i = 0; i < sides; i++) {
    const float a0 = DEG2RAD * centralAngle;
    const float a1 = DEG2RAD * (centralAngle + centralAngleStep);
    sgl_v2f(center.x, center.y);
    sgl_v2f(center.x + cosf(a1) * radius, center.y + sinf(a1) * radius);
    sgl_v2f(center.x + cosf(a0) * radius, center.y + sinf(a0) * radius);
    centralAngle += centralAngleStep;
  }
  sgl_end();
}
// Draw the outline of a regular polygon as a closed line loop.
inline void draw_poly_lines(Vector2Type center, int sides, float radius,
                            float rotation, Color color) {
  if (sides < 3)
    sides = 3;

  const float centralAngleStep = 360.0f / static_cast<float>(sides);
  float centralAngle = rotation;

  metal_draw_detail::set_color(color);
  sgl_begin_line_strip();
  for (int i = 0; i <= sides; i++) {
    const float a = DEG2RAD * centralAngle;
    sgl_v2f(center.x + cosf(a) * radius, center.y + sinf(a) * radius);
    centralAngle += centralAngleStep;
  }
  sgl_end();
}
// Draw a regular polygon outline with a given thickness, built from a quad
// per edge (inner/outer offset). Matches raylib's DrawPolyLinesEx.
inline void draw_poly_lines_ex(Vector2Type center, int sides, float radius,
                               float rotation, float lineThick, Color color) {
  if (sides < 3)
    sides = 3;

  const float centralAngleStep = 360.0f / static_cast<float>(sides);
  const float exteriorAngle = 360.0f / static_cast<float>(sides) * DEG2RAD;
  const float innerRadius =
      radius - lineThick * cosf(exteriorAngle / 2.0f);
  float centralAngle = rotation;

  metal_draw_detail::set_color(color);
  sgl_begin_triangles();
  for (int i = 0; i < sides; i++) {
    const float a0 = DEG2RAD * centralAngle;
    const float a1 = DEG2RAD * (centralAngle + centralAngleStep);

    const float outerX0 = center.x + cosf(a0) * radius;
    const float outerY0 = center.y + sinf(a0) * radius;
    const float outerX1 = center.x + cosf(a1) * radius;
    const float outerY1 = center.y + sinf(a1) * radius;
    const float innerX0 = center.x + cosf(a0) * innerRadius;
    const float innerY0 = center.y + sinf(a0) * innerRadius;
    const float innerX1 = center.x + cosf(a1) * innerRadius;
    const float innerY1 = center.y + sinf(a1) * innerRadius;

    // Two triangles form the thick edge quad between this vertex and the
    // next (winding matches raylib's DrawPolyLinesEx).
    sgl_v2f(outerX0, outerY0);
    sgl_v2f(innerX1, innerY1);
    sgl_v2f(innerX0, innerY0);

    sgl_v2f(outerX0, outerY0);
    sgl_v2f(outerX1, outerY1);
    sgl_v2f(innerX1, innerY1);

    centralAngle += centralAngleStep;
  }
  sgl_end();
}

inline void set_mouse_cursor(int cursor_id) {
  sapp_set_mouse_cursor(static_cast<sapp_mouse_cursor>(cursor_id));
}

namespace detail {
inline afterhours::Font &default_font_override() {
  static afterhours::Font font{};
  return font;
}
} // namespace detail

inline void set_default_font(afterhours::Font font) {
  detail::default_font_override() = font;
}

inline void clear_default_font() { detail::default_font_override() = {}; }
inline afterhours::Font get_default_font() {
  return detail::default_font_override();
}

inline afterhours::Font get_unset_font() { return get_default_font(); }

// Reused across render textures. Not destroyed on unload: sokol_gl's pipeline
// pool is not reachable from here, so destroying a context strands its
// pipelines. Bounded by the number of distinct format combinations, which is
// one or two in practice.
inline sgl_context sgl_context_for(sg_pixel_format color_fmt,
                                   sg_pixel_format depth_fmt, int sample_count) {
  struct Key {
    int c, d, s;
    bool operator==(const Key &o) const {
      return c == o.c && d == o.d && s == o.s;
    }
  };
  static std::vector<std::pair<Key, uint32_t>> cache;
  const Key key{(int)color_fmt, (int)depth_fmt, sample_count};
  for (const auto &[k, id] : cache)
    if (k == key)
      return {id};

  sgl_context_desc_t ctx_desc{};
  ctx_desc.color_format = color_fmt;
  ctx_desc.depth_format = depth_fmt;
  ctx_desc.sample_count = sample_count;
  const sgl_context ctx = sgl_make_context(&ctx_desc);
  if (ctx.id != SG_INVALID_ID)
    cache.push_back({key, ctx.id});
  return ctx;
}

inline uint32_t render_texture_capture_image_id(
    const graphics::RenderTextureType &rt) {
  return rt.resolve_img_id ? rt.resolve_img_id : rt.color_img_id;
}

inline graphics::RenderTextureType load_render_texture_with_samples(int w,
                                                                      int h,
                                                                      int samples) {
  graphics::RenderTextureType rt;
  rt.width = w;
  rt.height = h;

  // Query swapchain defaults so render texture formats/sample counts match.
  const auto &env = sg_query_desc().environment.defaults;
  sg_pixel_format color_fmt = env.color_format;
  if (color_fmt == _SG_PIXELFORMAT_DEFAULT)
    color_fmt = SG_PIXELFORMAT_BGRA8;
  sg_pixel_format depth_fmt = env.depth_format;
  if (depth_fmt == _SG_PIXELFORMAT_DEFAULT)
    depth_fmt = SG_PIXELFORMAT_DEPTH_STENCIL;
  int sc = samples > 1 ? samples : env.sample_count;
  if (sc <= 0)
    sc = 1;
  rt.sample_count = sc;

  sg_image_desc cd{};
  cd.usage.color_attachment = true;
  cd.usage.immutable = true;
  cd.width = w;
  cd.height = h;
  cd.pixel_format = color_fmt;
  cd.sample_count = sc;
  cd.label = "rt-color";
  sg_image color = sg_make_image(&cd);
  if (sg_query_image_state(color) != SG_RESOURCESTATE_VALID) {
    log_error("load_render_texture: color image creation failed ({}x{})", w, h);
    sg_destroy_image(color);
    return rt; // empty (only width/height set) — caller sees invalid ids
  }

  sg_image_desc dd{};
  dd.usage.depth_stencil_attachment = true;
  dd.usage.immutable = true;
  dd.width = w;
  dd.height = h;
  dd.pixel_format = depth_fmt;
  dd.sample_count = sc;
  dd.label = "rt-depth";
  sg_image depth = sg_make_image(&dd);
  if (sg_query_image_state(depth) != SG_RESOURCESTATE_VALID) {
    log_error("load_render_texture: depth image creation failed ({}x{})", w, h);
    sg_destroy_image(depth);
    sg_destroy_image(color);
    return rt;
  }

  sg_view_desc cvd{};
  cvd.color_attachment.image = color;
  cvd.label = "rt-color-view";
  sg_view color_view = sg_make_view(&cvd);
  if (sg_query_view_state(color_view) != SG_RESOURCESTATE_VALID) {
    log_error("load_render_texture: color view creation failed");
    sg_destroy_view(color_view);
    sg_destroy_image(depth);
    sg_destroy_image(color);
    return rt;
  }

  sg_view_desc dvd{};
  dvd.depth_stencil_attachment.image = depth;
  dvd.label = "rt-depth-view";
  sg_view depth_view = sg_make_view(&dvd);
  if (sg_query_view_state(depth_view) != SG_RESOURCESTATE_VALID) {
    log_error("load_render_texture: depth view creation failed");
    sg_destroy_view(depth_view);
    sg_destroy_view(color_view);
    sg_destroy_image(depth);
    sg_destroy_image(color);
    return rt;
  }

  // sokol validates that pairing: tex/capture read the 1x resolve image.
  sg_image resolve{};
  sg_view resolve_view{};
  if (sc > 1) {
    sg_image_desc rd{};
    rd.usage.resolve_attachment = true;
    rd.usage.immutable = true;
    rd.width = w;
    rd.height = h;
    rd.pixel_format = color_fmt;
    rd.sample_count = 1;
    rd.label = "rt-resolve";
    resolve = sg_make_image(&rd);
    if (sg_query_image_state(resolve) != SG_RESOURCESTATE_VALID) {
      log_error("load_render_texture: resolve image creation failed");
      sg_destroy_image(resolve);
      sg_destroy_view(depth_view);
      sg_destroy_view(color_view);
      sg_destroy_image(depth);
      sg_destroy_image(color);
      return rt;
    }
    sg_view_desc rvd{};
    rvd.resolve_attachment.image = resolve;
    rvd.label = "rt-resolve-view";
    resolve_view = sg_make_view(&rvd);
    if (sg_query_view_state(resolve_view) != SG_RESOURCESTATE_VALID) {
      log_error("load_render_texture: resolve view creation failed");
      sg_destroy_view(resolve_view);
      sg_destroy_image(resolve);
      sg_destroy_view(depth_view);
      sg_destroy_view(color_view);
      sg_destroy_image(depth);
      sg_destroy_image(color);
      return rt;
    }
  }

  sg_view_desc tvd{};
  tvd.texture.image = sc > 1 ? resolve : color;
  tvd.label = "rt-tex-view";
  sg_view tex_view = sg_make_view(&tvd);
  if (sg_query_view_state(tex_view) != SG_RESOURCESTATE_VALID) {
    log_error("load_render_texture: texture view creation failed");
    sg_destroy_view(tex_view);
    if (resolve_view.id) sg_destroy_view(resolve_view);
    if (resolve.id) sg_destroy_image(resolve);
    sg_destroy_view(depth_view);
    sg_destroy_view(color_view);
    sg_destroy_image(depth);
    sg_destroy_image(color);
    return rt;
  }

  sg_sampler_desc sd{};
  sd.min_filter = SG_FILTER_LINEAR;
  sd.mag_filter = SG_FILTER_LINEAR;
  sd.wrap_u = SG_WRAP_CLAMP_TO_EDGE;
  sd.wrap_v = SG_WRAP_CLAMP_TO_EDGE;
  sd.label = "rt-sampler";
  sg_sampler smp = sg_make_sampler(&sd);
  if (sg_query_sampler_state(smp) != SG_RESOURCESTATE_VALID) {
    log_error("load_render_texture: sampler creation failed");
    sg_destroy_sampler(smp);
    sg_destroy_view(tex_view);
    if (resolve_view.id) sg_destroy_view(resolve_view);
    if (resolve.id) sg_destroy_image(resolve);
    sg_destroy_view(depth_view);
    sg_destroy_view(color_view);
    sg_destroy_image(depth);
    sg_destroy_image(color);
    return rt;
  }

  rt.color_img_id = color.id;
  rt.depth_img_id = depth.id;
  rt.color_view_id = color_view.id;
  rt.depth_view_id = depth_view.id;
  rt.tex_view_id = tex_view.id;
  rt.resolve_img_id = resolve.id;
  rt.resolve_view_id = resolve_view.id;
  rt.sampler_id = smp.id;
  // One create per successful render target, as on raylib: the sokol
  // images/views/sampler above are the creation. The sgl context is made
  // lazily in begin_texture_mode and shared/cached per format, so it is
  // not counted separately.
  render_counters::note_create();
  return rt;
}

inline graphics::RenderTextureType load_render_texture(int w, int h) {
  return load_render_texture_with_samples(w, h, 1);
}

inline graphics::RenderTextureType load_msaa_render_texture(int w, int h,
                                                             int samples) {
  return load_render_texture_with_samples(w, h, samples);
}

inline void unload_render_texture(graphics::RenderTextureType &rt) {
  // Post-shutdown: a pooled target can outlive shutdown in a static.
  if (!sg_isvalid()) {
    rt = {};
    return;
  }
  // The sgl context is shared and outlives this texture, see sgl_context_for.
  if (rt.tex_view_id)
    sg_destroy_view({rt.tex_view_id});
  if (rt.resolve_view_id)
    sg_destroy_view({rt.resolve_view_id});
  if (rt.resolve_img_id)
    sg_destroy_image({rt.resolve_img_id});
  if (rt.depth_view_id)
    sg_destroy_view({rt.depth_view_id});
  if (rt.color_view_id)
    sg_destroy_view({rt.color_view_id});
  if (rt.depth_img_id)
    sg_destroy_image({rt.depth_img_id});
  if (rt.color_img_id)
    sg_destroy_image({rt.color_img_id});
  if (rt.sampler_id)
    sg_destroy_sampler({rt.sampler_id});
  rt = {};
}

// End the active pass, flushing fontstash and the sgl command list into
// it. Ending an offscreen pass also commits: sokol_gl uploads its vertex
// buffer once per sg_commit and rewinds its command list there, so without
// a commit at an offscreen pass switch the next pass would redraw this
// pass's commands and drop its own (their vertices were never uploaded).
// That is what makes nested texture modes work at all on sokol. The commit
// also submits any swapchain pass ended earlier in the frame; a texture
// detour already ends that pass and the caller restarts it, so nothing
// that would have survived is lost.
inline void finish_active_pass() {
  if (!graphics::metal_detail::g_pass_active)
    return;
  const bool offscreen =
      graphics::metal_detail::g_active_rt_color_view_id != 0;
  graphics::metal_detail::flush_pass_draws();
  sg_end_pass();
  graphics::metal_detail::g_pass_active = false;
  graphics::metal_detail::g_active_rt_color_view_id = 0;
  if (offscreen) {
    graphics::metal_detail::commit_frame();
    graphics::metal_detail::g_frame_dirty = false;
  }
}

// Switch the active pass to rt. Returns false without touching the current
// pass when rt is unloaded or its sgl context cannot be created, so the
// caller can roll its stack push back. Reapplying blend here is the point:
// sgl_defaults() loads sokol_gl's blend-off default pipeline and identities
// the matrices, while blend::current() still names the tracked mode --
// without the reapply, a resumed target draws with the wrong pipeline until
// the next set_blend_mode call (which dedups against the tracked mode and
// would not repair it).
inline bool activate_texture_mode(graphics::RenderTextureType &rt,
                                  bool clear_depth = true) {
  graphics::metal_detail::ensure_sokol_gl_and_fonts();
  if (rt.color_view_id == 0) {
    log_error("begin_texture_mode: render texture is not loaded");
    return false;
  }
  if (rt.sgl_ctx_id == 0) {
    const auto cdesc = sg_query_image_desc({rt.color_img_id});
    const auto ddesc = sg_query_image_desc({rt.depth_img_id});
    const sgl_context ctx =
        sgl_context_for(cdesc.pixel_format, ddesc.pixel_format, cdesc.sample_count);
    if (ctx.id == SG_INVALID_ID) {
      log_error("begin_texture_mode: sgl context creation failed");
      return false;
    }
    rt.sgl_ctx_id = ctx.id;
  }

  // If this render texture's pass is already active, continue drawing
  // into the existing pass (matches Raylib's begin_texture_mode behavior).
  // The stack still counts the nested begin: the matching end pops one
  // frame and resumes this same pass.
  if (graphics::metal_detail::g_pass_active &&
      graphics::metal_detail::g_active_rt_color_view_id == rt.color_view_id) {
    return true;
  }

  // Flush and end the current pass (swapchain or another offscreen). The
  // camera stack is not unwound here: begin_texture_mode pushed the
  // modelview before suspending, and end_texture_mode pops it back.
  finish_active_pass();
  graphics::metal_detail::g_direct_transforms.clear();

  // Switch to the render texture's sgl context (matching pixel format)
  sgl_set_context({rt.sgl_ctx_id});

  sg_pass pass{};
  pass.action.colors[0].load_action = SG_LOADACTION_LOAD;
  // A resumed target keeps its depth: a detour in the middle of a 3D
  // frame must not hand the rest of the frame an empty depth buffer.
  pass.action.depth.load_action =
      clear_depth ? SG_LOADACTION_CLEAR : SG_LOADACTION_LOAD;
  pass.action.depth.clear_value = 1.0f;
  pass.attachments.colors[0] = {rt.color_view_id};
  if (rt.resolve_view_id) {
    pass.attachments.resolves[0] = {rt.resolve_view_id};
    pass.action.colors[0].store_action = SG_STOREACTION_DONTCARE;
  }
  pass.attachments.depth_stencil = {rt.depth_view_id};
  sg_begin_pass(&pass);
  graphics::metal_detail::g_pass_active = true;
  graphics::metal_detail::g_frame_dirty = true;
  graphics::metal_detail::g_active_rt_color_view_id = rt.color_view_id;

  sgl_defaults();
  // Reapply the tracked blend (mode or separate factors) on this context:
  // the pipeline cache is keyed by context, so MSAA targets get a pipeline
  // with their sample count instead of the old fixed alpha pipeline.
  sgl_load_pipeline(detail_lowlevel::current_blend_pipeline());
  // A fresh pass starts with a full scissor; end_texture_mode restores a
  // resumed frame's saved scissor after activation.
  current_scissor().reset();
  sgl_scissor_rect(0, 0, rt.width, rt.height, true);
  sgl_matrix_mode_projection();
  // Apply GL→Metal clip-space Z fixup before the ortho projection.
  // clang-format off
  static const float gl_to_metal[16] = {
      1,0,0,0,  0,1,0,0,  0,0,0.5f,0,  0,0,0.5f,1
  };
  // clang-format on
  sgl_load_matrix(gl_to_metal);
  // Logical, not physical: a supersampled target rasterises the same drawing
  // into more pixels rather than shrinking it into a corner.
  const int s = rt.scale > 0 ? rt.scale : 1;
  const float logical_w =
      rt.logical_width > 0.f ? rt.logical_width
                             : static_cast<float>(rt.width / s);
  const float logical_h =
      rt.logical_height > 0.f ? rt.logical_height
                              : static_cast<float>(rt.height / s);
  sgl_ortho(0.0f, logical_w, logical_h, 0.0f, -1.0f, 1.0f);
  sgl_matrix_mode_modelview();
  {
    const auto cdesc = sg_query_image_desc({rt.color_img_id});
    const auto ddesc = sg_query_image_desc({rt.depth_img_id});
    graphics::metal_detail::g_active_pass = graphics::metal_detail::ActivePass{
        logical_w, logical_h, rt.width, rt.height, cdesc.pixel_format,
        ddesc.pixel_format, cdesc.sample_count, rt.sgl_ctx_id, true};
  }
  graphics::metal_detail::begin_pass_layers();

  graphics::metal_detail::g_in_texture_mode = true;
  return true;
}

inline bool begin_texture_mode(graphics::RenderTextureType &rt) {
  graphics::metal_detail::ensure_sokol_gl_and_fonts();
  if (rt.color_view_id == 0) {
    log_error("begin_texture_mode: render texture is not loaded");
    return false;
  }
  auto &stack = texture_mode_stack();
  // Snapshot the suspended frame's scissor/camera so its resume restores
  // them; the modelview push preserves its camera transform across
  // sgl_defaults() (which identities the pushed copy, not the original).
  if (!stack.empty()) {
    stack.back().scissor = current_scissor();
    stack.back().camera_depth = graphics::metal_detail::g_camera_mode_depth;
  }
  const std::uint32_t push_ctx_id = sgl_get_context().id;
  sgl_matrix_mode_modelview();
  sgl_push_matrix();
  // Always push, even for the already-active target: begins and ends must
  // balance, so a deduped begin would let one end pop the outer frame.
  stack.push_back(TextureModeFrame{&rt, rt.color_view_id, 0, push_ctx_id,
                                   std::nullopt,
                                   graphics::metal_detail::g_camera_mode_depth,
                                   graphics::metal_detail::g_direct_transforms});
  if (!activate_texture_mode(rt)) {
    // Activation failed before switching passes: roll the push back so the
    // outer frame (and its pass) is exactly as it was.
    stack.pop_back();
    sgl_matrix_mode_modelview();
    sgl_pop_matrix();
    return false;
  }
  stack.back().sgl_ctx_id = rt.sgl_ctx_id;
  return true;
}

bool blur_render_texture_region(const graphics::RenderTextureType &src,
                                const graphics::RenderTextureType &dst,
                                RectangleType src_rect, RectangleType dest_rect,
                                Vector2Type direction, float saturation);
graphics::RenderTextureType *active_render_texture();

// The readable frame, copied. src keeps the convention the raylib blit
// and BlurPass already used -- physical pixels, y from the bottom --
// because changing it here would silently flip an existing caller. A
// swapchain has nothing to copy from and says so.
inline void copy_screen_to_render_texture(graphics::RenderTextureType &dst,
                                          RectangleType src) {
  graphics::RenderTextureType *source = active_render_texture();
  if (!source || source->color_img_id == 0)
    source = &graphics::metal_detail::g_window_rt;
  if (source->color_img_id == 0 || dst.color_img_id == 0) {
    graphics::require_readable_frame();
    log_error("copy_screen_to_render_texture: no readable frame yet "
              "(Config::readable_frame)");
    return;
  }
  const RectangleType top{src.x, source->height - src.y - src.height,
                          src.width, src.height};
  if (!begin_texture_mode(dst))
    return;
  blur_render_texture_region(
      *source, dst, top,
      RectangleType{0, 0, static_cast<float>(dst.width),
                    static_cast<float>(dst.height)},
      Vector2Type{0, 0}, 1.f);
  end_texture_mode();
}

inline void end_texture_mode() {
  auto &stack = texture_mode_stack();
  if (stack.empty()) {
    // No frame was begun through begin_texture_mode (or the stack was
    // already drained): keep the legacy unwind so a stray end still closes
    // the pass instead of leaving it dangling.
    while (graphics::metal_detail::g_camera_mode_depth > 0) {
      sgl_matrix_mode_modelview();
      sgl_pop_matrix();
      --graphics::metal_detail::g_camera_mode_depth;
    }
    finish_active_pass();
    if (graphics::metal_detail::g_sgl_ready)
      sgl_set_context(sgl_default_context());
    graphics::metal_detail::g_in_texture_mode = false;
    graphics::metal_detail::g_direct_transforms.clear();
    current_scissor().reset();
    return;
  }

  // Pop the finished frame, then any suspended frames whose target was
  // resized or unloaded while suspended: resuming one would bind destroyed
  // views. Their modelview pushes are counted for the restore below.
  std::vector<std::uint32_t> ended_push_ctxs;
  ended_push_ctxs.push_back(stack.back().push_ctx_id);
  std::vector<Transform2D> direct_transforms = stack.back().direct_transforms;
  stack.pop_back();
  while (!stack.empty()) {
    const TextureModeFrame &candidate = stack.back();
    if (candidate.rt && candidate.rt->color_view_id != 0 &&
        candidate.rt->color_view_id == candidate.color_view_id)
      break;
    log_error("end_texture_mode: resumed render texture was resized or "
              "unloaded while suspended; dropping it");
    ended_push_ctxs.push_back(candidate.push_ctx_id);
    direct_transforms = candidate.direct_transforms;
    stack.pop_back();
  }

  // Unwind cameras begun inside the ended frame on its context, down to
  // the resumed frame's depth (0 when returning to the screen).
  const int target_camera_depth =
      stack.empty() ? 0 : stack.back().camera_depth;
  bool unwound = false;
  while (graphics::metal_detail::g_camera_mode_depth > target_camera_depth) {
    sgl_matrix_mode_modelview();
    sgl_pop_matrix();
    --graphics::metal_detail::g_camera_mode_depth;
    unwound = true;
  }
  if (unwound)
    log_warn("end_texture_mode: cleared unbalanced begin_mode_2d stack");

  if (stack.empty()) {
    finish_active_pass();
    // Restore the default sgl context (swapchain format). The caller is
    // responsible for starting the next pass (via begin_drawing or another
    // begin_texture_mode).
    if (graphics::metal_detail::g_sgl_ready)
      sgl_set_context(sgl_default_context());
    graphics::metal_detail::g_in_texture_mode = false;
    graphics::metal_detail::g_camera_mode_depth = 0;
    // Restore the modelview pushes the ended frames made on the default
    // context (a camera active on the screen survives a texture detour).
    sgl_matrix_mode_modelview();
    for (const std::uint32_t ctx_id : ended_push_ctxs)
      if (ctx_id == sgl_default_context().id)
        sgl_pop_matrix();
    graphics::metal_detail::g_direct_transforms = direct_transforms;
    current_scissor().reset();
    return;
  }

  // The resumed frame's context existed when it was suspended, so
  // activation failing here is unreachable in practice; drop and retry
  // with the next frame rather than leaving a half-resumed stack.
  while (!stack.empty() &&
         !activate_texture_mode(*stack.back().rt, false)) {
    log_error("end_texture_mode: could not reactivate resumed render "
              "texture; dropping it");
    ended_push_ctxs.push_back(stack.back().push_ctx_id);
    direct_transforms = stack.back().direct_transforms;
    stack.pop_back();
  }
  if (stack.empty()) {
    // Every suspended frame failed to reactivate: close the ended pass
    // and fall back to the screen state.
    finish_active_pass();
    if (graphics::metal_detail::g_sgl_ready)
      sgl_set_context(sgl_default_context());
    graphics::metal_detail::g_in_texture_mode = false;
    graphics::metal_detail::g_camera_mode_depth = 0;
    graphics::metal_detail::g_direct_transforms = direct_transforms;
    current_scissor().reset();
    return;
  }
  TextureModeFrame &frame = stack.back();
  frame.sgl_ctx_id = frame.rt->sgl_ctx_id;
  // Pop the modelview pushes the ended frames made on this context: the
  // top one is the copy sgl_defaults() just identitied, so the resumed
  // frame's camera transform is back on top.
  sgl_matrix_mode_modelview();
  for (const std::uint32_t ctx_id : ended_push_ctxs)
    if (ctx_id == frame.sgl_ctx_id)
      sgl_pop_matrix();
  graphics::metal_detail::g_camera_mode_depth = frame.camera_depth;
  graphics::metal_detail::g_direct_transforms = direct_transforms;
  // Restore the suspended frame's scissor (a fresh pass starts full).
  if (frame.scissor) {
    const auto &s = *frame.scissor;
    begin_scissor_mode(s[0], s[1], s[2], s[3]);
  } else {
    current_scissor().reset();
    sgl_scissor_rect(0, 0, frame.rt->width, frame.rt->height, true);
  }
}

// Whether an offscreen detour can be taken from here. A swapchain pass
// cannot be left and returned to: ending it presents the drawable, and
// committing the detour puts a partial frame on screen.
inline bool offscreen_detour_available() {
  return !graphics::metal_detail::g_pass_active ||
         graphics::metal_detail::g_active_rt_color_view_id != 0;
}

// The readable window frame (Config::readable_frame). The target is the
// drawable's own size, so a live resize reallocates it at the next frame
// begin and nothing is ever stretched over a stale size; the window is
// single-sampled here, so there is no resolve to arrange. Presenting is
// one unblended quad in the swapchain pass the frame would otherwise have
// been drawn in.
inline bool begin_readable_window_frame() {
  namespace md = graphics::metal_detail;
  if (md::g_headless || !graphics::readable_frame_requested() ||
      md::g_pass_active)
    return false;
  const int width = sapp_width();
  const int height = sapp_height();
  if (width <= 0 || height <= 0)
    return false;
  if (md::g_window_rt.color_img_id == 0 || md::g_window_rt.width != width ||
      md::g_window_rt.height != height) {
    auto replacement = load_render_texture_with_samples(width, height, 1);
    if (replacement.color_img_id == 0)
      return false;
    unload_render_texture(md::g_window_rt);
    md::g_window_rt = replacement;
  }
  const float dpi = sapp_dpi_scale() > 0.f ? sapp_dpi_scale() : 1.f;
  md::g_window_rt.logical_width = static_cast<float>(width) / dpi;
  md::g_window_rt.logical_height = static_cast<float>(height) / dpi;
  md::g_window_rt.scale = std::max(1, static_cast<int>(std::lround(dpi)));
  if (!begin_texture_mode(md::g_window_rt))
    return false;
  md::g_window_frame_active = true;
  // What the swapchain pass action would have cleared to. The target is
  // retained, so without this a frame that draws less than the last one
  // presents the last one around the edges.
  const auto clear = md::g_pass_action.colors[0].clear_value;
  const auto byte = [](float v) {
    return static_cast<unsigned char>(
        std::lround(std::clamp(v, 0.f, 1.f) * 255.f));
  };
  blend::Separate replace;
  replace.src_rgb = blend::Factor::One;
  replace.dst_rgb = blend::Factor::Zero;
  replace.src_alpha = blend::Factor::One;
  replace.dst_alpha = blend::Factor::Zero;
  blend_separate_scope writing(replace);
  draw_rectangle(RectangleType{0, 0, md::g_window_rt.logical_width,
                               md::g_window_rt.logical_height},
                 Color{byte(clear.r), byte(clear.g), byte(clear.b),
                       byte(clear.a)});
  return true;
}

inline bool present_readable_window_frame() {
  namespace md = graphics::metal_detail;
  if (!md::g_window_frame_active)
    return false;
  md::g_window_frame_active = false;
  while (!texture_mode_stack().empty())
    end_texture_mode();
  if (md::g_pass_active)
    end_texture_mode();
  const auto &rt = md::g_window_rt;
  md::begin_swapchain_pass();
  // Unblended, and the tracked blend is left alone: the next target to
  // start reapplies it.
  sgl_load_default_pipeline();
  sgl_enable_texture();
  sgl_texture({rt.tex_view_id}, {rt.sampler_id});
  sgl_begin_quads();
  sgl_c4b(255, 255, 255, 255);
  sgl_v2f_t2f(0.f, 0.f, 0.f, 0.f);
  sgl_v2f_t2f(rt.logical_width, 0.f, 1.f, 0.f);
  sgl_v2f_t2f(rt.logical_width, rt.logical_height, 1.f, 1.f);
  sgl_v2f_t2f(0.f, rt.logical_height, 0.f, 1.f);
  sgl_end();
  sgl_disable_texture();
  graphics::metal_detail::flush_pass_draws();
  sg_end_pass();
  md::g_pass_active = false;
  graphics::metal_detail::commit_frame();
  md::g_frame_dirty = false;
  return true;
}

inline void unload_readable_window_frame() {
  graphics::metal_detail::g_window_frame_active = false;
  unload_render_texture(graphics::metal_detail::g_window_rt);
}

// sokol_gl only rewinds its command queue at sg_commit, so a custom
// pipeline pass after ordinary drawing would get that drawing replayed
// over it at end_texture_mode. A readback blit also waits for the GPU,
// and an uncommitted buffer ahead of it is a wait that never ends.
inline bool commit_pending_gpu_work() {
  if (graphics::metal_detail::g_pass_active)
    return false;
  if (graphics::metal_detail::g_frame_dirty) {
    graphics::metal_detail::commit_frame();
    graphics::metal_detail::g_frame_dirty = false;
  }
  return true;
}

// Textured quad with the blur.fs weights; direction (0,0) copies exactly.
struct TexturedQuadParams {
  float direction[2];
  float dst_pos[2];
  float dst_size[2];
  float dst_extent[2];
  float src_pos[2];
  float src_size[2];
  float extras[4] = {1.f, 0.f, 0.f, 0.f}; // saturation, then padding
};

inline bool textured_quad_render_texture(const graphics::RenderTextureType &src,
                                         const graphics::RenderTextureType &dst,
                                         const TexturedQuadParams &params) {
  auto &state = graphics::metal_detail::g_blur_pipeline;
  if (state.failed)
    return false;
#ifdef AFTER_HOURS_USE_VULKAN
  log_error("@notimplemented textured_quad_render_texture on the Vulkan backend");
  throw std::runtime_error("textured_quad_render_texture is not implemented on the Vulkan backend");
#endif
  if (!state.ready) {
    static constexpr const char *VS_SOURCE = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct VsOut { float4 pos [[position]]; float2 uv; };
struct Params {
  float2 direction; float2 dst_pos; float2 dst_size; float2 dst_extent;
  float2 src_pos; float2 src_size; float4 extras;
};
vertex VsOut _main(uint vid [[vertex_id]], constant Params &p [[buffer(0)]]) {
  float2 q = float2(float((vid << 1) & 2), float(vid & 2)) * 0.5f;
  float2 px = p.dst_pos + q * p.dst_size;
  VsOut o;
  o.uv = p.src_pos + q * p.src_size;
  o.pos = float4(px.x / p.dst_extent.x * 2.0f - 1.0f,
                 1.0f - px.y / p.dst_extent.y * 2.0f, 0.0f, 1.0f);
  return o;
}
)MSL";
    static constexpr const char *FS_SOURCE = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct FsIn { float4 pos [[position]]; float2 uv; };
struct Params {
  float2 direction; float2 dst_pos; float2 dst_size; float2 dst_extent;
  float2 src_pos; float2 src_size; float4 extras;
};
fragment float4 _main(FsIn in [[stage_in]], texture2d<float> tex [[texture(0)]],
                      sampler smp [[sampler(0)]], constant Params &p [[buffer(0)]]) {
  float4 sum = tex.sample(smp, in.uv) * 0.2270270270f;
  sum += tex.sample(smp, in.uv + p.direction * 1.3846153846f) * 0.3162162162f;
  sum += tex.sample(smp, in.uv - p.direction * 1.3846153846f) * 0.3162162162f;
  sum += tex.sample(smp, in.uv + p.direction * 3.2307692308f) * 0.0702702703f;
  sum += tex.sample(smp, in.uv - p.direction * 3.2307692308f) * 0.0702702703f;
  float grey = dot(sum.rgb, float3(0.2126f, 0.7152f, 0.0722f));
  sum.rgb = grey + (sum.rgb - grey) * p.extras.x;
  return sum;
}
)MSL";
    sg_shader_desc sd{};
    sd.vertex_func.source = VS_SOURCE;
    sd.fragment_func.source = FS_SOURCE;
    sd.uniform_blocks[0].stage = SG_SHADERSTAGE_VERTEX;
    sd.uniform_blocks[0].size = sizeof(TexturedQuadParams);
    sd.uniform_blocks[0].msl_buffer_n = 0;
    sd.uniform_blocks[1].stage = SG_SHADERSTAGE_FRAGMENT;
    sd.uniform_blocks[1].size = sizeof(TexturedQuadParams);
    sd.uniform_blocks[1].msl_buffer_n = 0;
    sd.views[0].texture.stage = SG_SHADERSTAGE_FRAGMENT;
    sd.views[0].texture.image_type = SG_IMAGETYPE_2D;
    sd.views[0].texture.sample_type = SG_IMAGESAMPLETYPE_FLOAT;
    sd.views[0].texture.msl_texture_n = 0;
    sd.samplers[0].stage = SG_SHADERSTAGE_FRAGMENT;
    sd.samplers[0].sampler_type = SG_SAMPLERTYPE_FILTERING;
    sd.samplers[0].msl_sampler_n = 0;
    sd.texture_sampler_pairs[0].stage = SG_SHADERSTAGE_FRAGMENT;
    sd.texture_sampler_pairs[0].view_slot = 0;
    sd.texture_sampler_pairs[0].sampler_slot = 0;
    sd.label = "ah-textured-quad-shader";
    state.shader = sg_make_shader(&sd);
    if (sg_query_shader_state(state.shader) != SG_RESOURCESTATE_VALID) {
      state.failed = true;
      log_error("textured_quad_render_texture: shader creation failed");
      return false;
    }
    const auto dst_desc = sg_query_image_desc({dst.color_img_id});
    sg_pipeline_desc pd{};
    pd.shader = state.shader;
    pd.primitive_type = SG_PRIMITIVETYPE_TRIANGLE_STRIP;
    pd.colors[0].pixel_format = dst_desc.pixel_format;
    pd.depth.pixel_format = SG_PIXELFORMAT_DEPTH_STENCIL;
    pd.depth.write_enabled = false;
    pd.depth.compare = SG_COMPAREFUNC_ALWAYS;
    pd.sample_count = dst_desc.sample_count;
    pd.label = "ah-textured-quad-pipeline";
    state.pip = sg_make_pipeline(&pd);
    if (sg_query_pipeline_state(state.pip) != SG_RESOURCESTATE_VALID) {
      state.failed = true;
      log_error("textured_quad_render_texture: pipeline creation failed");
      return false;
    }
    state.ready = true;
  }
  // Beside sokol_gl's list, in paint order: flushing that list here would
  // repaint it at pass end and lose whatever was recorded after the quad.
  const sg_pipeline pip = state.pip;
  const auto pass = graphics::metal_detail::g_active_pass;
  const auto scissor = graphics::metal_detail::g_pass_scissor;
  const std::uint32_t view = src.tex_view_id, sampler = src.sampler_id;
  graphics::metal_detail::queue_direct_draw(
      [pip, pass, scissor, view, sampler, params] {
        graphics::metal_detail::apply_pass_viewport(pass, scissor);
        sg_apply_pipeline(pip);
        sg_bindings bind{};
        bind.views[0] = {view};
        bind.samplers[0] = {sampler};
        sg_apply_bindings(&bind);
        sg_apply_uniforms(0, SG_RANGE(params));
        sg_apply_uniforms(1, SG_RANGE(params));
        sg_draw(0, 4, 1);
      });
  return true;
}

namespace metal_shader_detail {

// One pipeline per blend state and target. A shader drawn into the window
// and then into a supersampled capture needs both, and sokol would refuse
// the first in the second pass rather than degrade it.
inline sg_pipeline pipeline_for(graphics::metal_detail::ShaderRecord &rec,
                                const graphics::metal_detail::ActivePass &pass,
                                blend::Mode mode,
                                const blend::Separate &separate) {
  const std::string key =
      std::to_string(static_cast<int>(mode)) + "|" +
      graphics::metal_detail::separate_key(separate) + "|" +
      std::to_string(static_cast<int>(pass.color_format)) + "|" +
      std::to_string(static_cast<int>(pass.depth_format)) + "|" +
      std::to_string(pass.sample_count);
  if (const auto found = rec.pipelines.find(key); found != rec.pipelines.end())
    return found->second;
  sg_pipeline_desc pd{};
  pd.shader = rec.user_shader;
  pd.primitive_type = SG_PRIMITIVETYPE_TRIANGLE_STRIP;
  pd.colors[0].pixel_format = pass.color_format;
  pd.depth.pixel_format = pass.depth_format;
  pd.depth.write_enabled = false;
  pd.depth.compare = SG_COMPAREFUNC_ALWAYS;
  pd.sample_count = pass.sample_count;
  graphics::metal_detail::apply_blend(pd, mode, separate);
  pd.label = "ah-user-shader-pipeline";
  const sg_pipeline pip = sg_make_pipeline(&pd);
  if (sg_query_pipeline_state(pip) != SG_RESOURCESTATE_VALID) {
    log_error("draw_shader_rect: pipeline for '{}' was refused", rec.label);
    return {};
  }
  rec.pipelines.emplace(key, pip);
  return pip;
}

inline bool draw_quad(graphics::ShaderType &shader, RectangleType rect,
                      float uv_x, float uv_y, float uv_w, float uv_h,
                      Color tint, std::uint32_t view, std::uint32_t sampler) {
  auto it = graphics::metal_detail::g_shaders.find(shader.id);
  if (it == graphics::metal_detail::g_shaders.end() || !it->second.user()) {
    log_error("draw_shader_rect: not a user shader; the builtin shaders "
              "have their own passes");
    return false;
  }
  const auto pass = graphics::metal_detail::g_active_pass;
  if (!graphics::metal_detail::g_pass_active || !pass.valid) {
    log_error("draw_shader_rect: no pass is drawing");
    return false;
  }
  if (!(rect.width > 0.f) || !(rect.height > 0.f))
    return false;
  if (!view && it->second.bound_view) {
    view = it->second.bound_view;
    sampler = it->second.bound_sampler;
  }
  if (it->second.sampled_texture != (view != 0)) {
    log_error("draw_shader_rect: '{}' {}",
              it->second.label,
              it->second.sampled_texture
                  ? "declared a sampled texture, so it draws with "
                    "draw_shader_texture()"
                  : "declared no sampled texture, so there is nothing to "
                    "bind");
    return false;
  }
  const sg_pipeline pip =
      pipeline_for(it->second, pass, blend::current(), blend::current_separate());
  if (!pip.id)
    return false;
  graphics::metal_detail::ShaderQuadParams params{};
  params.color[0] = tint.r / 255.f;
  params.color[1] = tint.g / 255.f;
  params.color[2] = tint.b / 255.f;
  params.color[3] = tint.a / 255.f;
  {
    const Transform2D transform = graphics::metal_detail::direct_transform();
    const Vector2Type corners[4] = {
        transform.map({rect.x, rect.y}),
        transform.map({rect.x + rect.width, rect.y}),
        transform.map({rect.x, rect.y + rect.height}),
        transform.map({rect.x + rect.width, rect.y + rect.height})};
    for (int i = 0; i < 4; ++i) {
      params.corners[i * 2] = corners[i].x;
      params.corners[i * 2 + 1] = corners[i].y;
    }
  }
  params.rect_size[0] = rect.width;
  params.rect_size[1] = rect.height;
  params.target_size[0] = pass.logical_w;
  params.target_size[1] = pass.logical_h;
  params.uv_pos[0] = uv_x;
  params.uv_pos[1] = uv_y;
  params.uv_size[0] = uv_w;
  params.uv_size[1] = uv_h;
  const auto scissor = graphics::metal_detail::g_pass_scissor;
  const std::uint32_t id = shader.id;
  // Snapshot, not a reference: the quad draws at pass flush, and a uniform
  // set after it belongs to the next quad.
  const std::vector<std::uint8_t> uniforms = it->second.uniform_bytes;
  capture::record("shader_rect", rect, tint);
  graphics::metal_detail::queue_direct_draw(
      [id, pip, pass, scissor, params, view, sampler, uniforms] {
        // Unloaded between the draw and the pass flush: its pipeline is
        // gone with it, so the quad is too.
        if (!graphics::metal_detail::g_shaders.contains(id))
          return;
        graphics::metal_detail::apply_pass_viewport(pass, scissor);
        sg_apply_pipeline(pip);
        if (view) {
          sg_bindings bind{};
          bind.views[0] = {view};
          bind.samplers[0] = {sampler};
          sg_apply_bindings(&bind);
        }
        sg_apply_uniforms(0, SG_RANGE(params));
        if (!uniforms.empty()) {
          const sg_range block{uniforms.data(), uniforms.size()};
          sg_apply_uniforms(1, &block);
        }
        sg_draw(0, 4, 1);
      });
  return true;
}

} // namespace metal_shader_detail

// The quad a user fragment program runs on (shader_source.h), under the
// 2D modelview, scissor and blend mode in force, in paint order.
inline bool draw_shader_rect(graphics::ShaderType &shader, RectangleType rect,
                             Color tint) {
  return metal_shader_detail::draw_quad(shader, rect, 0.f, 0.f, 1.f, 1.f,
                                        tint, 0, 0);
}

inline bool draw_shader_texture(graphics::ShaderType &shader, TextureType tex,
                                RectangleType src, RectangleType dest,
                                Color tint) {
  if (!tex.view_id || !(tex.width > 0.f) || !(tex.height > 0.f))
    return false;
  return metal_shader_detail::draw_quad(
      shader, dest, src.x / tex.width, src.y / tex.height,
      src.width / tex.width, src.height / tex.height, tint, tex.view_id,
      tex.sampler_id);
}

inline bool blur_render_texture(const graphics::RenderTextureType &src,
                                const graphics::RenderTextureType &dst,
                                float dir_x, float dir_y) {
  const float w = static_cast<float>(dst.width), h = static_cast<float>(dst.height);
  const TexturedQuadParams params{{dir_x, dir_y}, {0.f, 0.f}, {w, h}, {w, h}, {0.f, 1.f}, {1.f, -1.f}};
  return textured_quad_render_texture(src, dst, params);
}

// One separable pass, or an exact copy when the direction is zero, from a
// physical top-left region of src into dst, which must be the active
// target. Unblended: the region replaces what was in the scratch target.
inline bool blur_render_texture_region(const graphics::RenderTextureType &src,
                                       const graphics::RenderTextureType &dst,
                                       RectangleType src_rect,
                                       RectangleType dest_rect,
                                       Vector2Type direction,
                                       float saturation = 1.f) {
  if (src.width <= 0 || src.height <= 0 || dst.width <= 0 || dst.height <= 0)
    return false;
#ifdef AFTER_HOURS_USE_VULKAN
  // The textured quad below throws on Vulkan; glass drawing sharp is a
  // better answer than a card taking the app down.
  log_error("@notimplemented blur_render_texture_region on the Vulkan backend");
  return false;
#endif
  TexturedQuadParams params{
      {direction.x, direction.y},
      {dest_rect.x, dest_rect.y},
      {dest_rect.width, dest_rect.height},
      {static_cast<float>(dst.width), static_cast<float>(dst.height)},
      {src_rect.x / src.width, src_rect.y / src.height},
      {src_rect.width / src.width, src_rect.height / src.height}};
  params.extras[0] = saturation;
  return textured_quad_render_texture(src, dst, params);
}

inline graphics::RenderTextureType *active_render_texture() {
  const auto &stack = texture_mode_stack();
  return stack.empty() ? nullptr : stack.back().rt;
}

// Full-target colour matrix in linear sRGB, then contrast on the encoded
// result; the Metal twin of resources/shaders/accessibility.fs.
struct ColorQuadParams {
  float dst_pos[2];
  float dst_size[2];
  float dst_extent[2];
  float src_pos[2];
  float src_size[2];
  float pad[2];
  float row0[4];
  float row1[4];
  float row2[4];
  float extra[4];
};

inline bool color_matrix_render_texture(const graphics::RenderTextureType &src,
                                        const graphics::RenderTextureType &dst,
                                        const ColorQuadParams &params) {
  auto &state = graphics::metal_detail::g_color_pipeline;
  if (state.failed)
    return false;
#ifdef AFTER_HOURS_USE_VULKAN
  (void)src; (void)dst; (void)params;
  log_error("@notimplemented color_matrix_render_texture on the Vulkan backend");
  return false;
#else
  if (!state.ready) {
    static constexpr const char *VS_SOURCE = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct VsOut { float4 pos [[position]]; float2 uv; };
struct Params {
  float2 dst_pos; float2 dst_size; float2 dst_extent; float2 src_pos;
  float2 src_size; float2 pad; float4 row0; float4 row1; float4 row2;
  float4 extra;
};
vertex VsOut _main(uint vid [[vertex_id]], constant Params &p [[buffer(0)]]) {
  float2 q = float2(float((vid << 1) & 2), float(vid & 2)) * 0.5f;
  float2 px = p.dst_pos + q * p.dst_size;
  VsOut o;
  o.uv = p.src_pos + q * p.src_size;
  o.pos = float4(px.x / p.dst_extent.x * 2.0f - 1.0f,
                 1.0f - px.y / p.dst_extent.y * 2.0f, 0.0f, 1.0f);
  return o;
}
)MSL";
    static constexpr const char *FS_SOURCE = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct FsIn { float4 pos [[position]]; float2 uv; };
struct Params {
  float2 dst_pos; float2 dst_size; float2 dst_extent; float2 src_pos;
  float2 src_size; float2 pad; float4 row0; float4 row1; float4 row2;
  float4 extra;
};
float3 to_linear(float3 c) {
  return mix(c / 12.92f, pow((c + 0.055f) / 1.055f, float3(2.4f)),
             step(0.04045f, c));
}
float3 to_srgb(float3 c) {
  c = clamp(c, 0.0f, 1.0f);
  return mix(c * 12.92f, 1.055f * pow(c, float3(1.0f / 2.4f)) - 0.055f,
             step(0.0031308f, c));
}
fragment float4 _main(FsIn in [[stage_in]], texture2d<float> tex [[texture(0)]],
                      sampler smp [[sampler(0)]], constant Params &p [[buffer(0)]]) {
  float4 source = tex.sample(smp, in.uv);
  float3 linear = to_linear(source.rgb);
  float3 mapped = float3(dot(p.row0.xyz, linear), dot(p.row1.xyz, linear),
                         dot(p.row2.xyz, linear));
  float3 encoded = to_srgb(mapped);
  encoded = clamp((encoded - 0.5f) * p.extra.x + 0.5f, 0.0f, 1.0f);
  return float4(encoded, source.a);
}
)MSL";
    sg_shader_desc sd{};
    sd.vertex_func.source = VS_SOURCE;
    sd.fragment_func.source = FS_SOURCE;
    sd.uniform_blocks[0].stage = SG_SHADERSTAGE_VERTEX;
    sd.uniform_blocks[0].size = sizeof(ColorQuadParams);
    sd.uniform_blocks[0].msl_buffer_n = 0;
    sd.uniform_blocks[1].stage = SG_SHADERSTAGE_FRAGMENT;
    sd.uniform_blocks[1].size = sizeof(ColorQuadParams);
    sd.uniform_blocks[1].msl_buffer_n = 0;
    sd.views[0].texture.stage = SG_SHADERSTAGE_FRAGMENT;
    sd.views[0].texture.image_type = SG_IMAGETYPE_2D;
    sd.views[0].texture.sample_type = SG_IMAGESAMPLETYPE_FLOAT;
    sd.views[0].texture.msl_texture_n = 0;
    sd.samplers[0].stage = SG_SHADERSTAGE_FRAGMENT;
    sd.samplers[0].sampler_type = SG_SAMPLERTYPE_FILTERING;
    sd.samplers[0].msl_sampler_n = 0;
    sd.texture_sampler_pairs[0].stage = SG_SHADERSTAGE_FRAGMENT;
    sd.texture_sampler_pairs[0].view_slot = 0;
    sd.texture_sampler_pairs[0].sampler_slot = 0;
    sd.label = "ah-color-quad-shader";
    state.shader = sg_make_shader(&sd);
    if (sg_query_shader_state(state.shader) != SG_RESOURCESTATE_VALID) {
      state.failed = true;
      log_error("color_matrix_render_texture: shader creation failed");
      return false;
    }
    const auto dst_desc = sg_query_image_desc({dst.color_img_id});
    sg_pipeline_desc pd{};
    pd.shader = state.shader;
    pd.primitive_type = SG_PRIMITIVETYPE_TRIANGLE_STRIP;
    pd.colors[0].pixel_format = dst_desc.pixel_format;
    pd.depth.pixel_format = SG_PIXELFORMAT_DEPTH_STENCIL;
    pd.depth.write_enabled = false;
    pd.depth.compare = SG_COMPAREFUNC_ALWAYS;
    pd.sample_count = dst_desc.sample_count;
    pd.label = "ah-color-quad-pipeline";
    state.pip = sg_make_pipeline(&pd);
    if (sg_query_pipeline_state(state.pip) != SG_RESOURCESTATE_VALID) {
      state.failed = true;
      log_error("color_matrix_render_texture: pipeline creation failed");
      return false;
    }
    state.ready = true;
  }
  // The same direct-draw queue blur and user shaders use. Flushing
  // sokol_gl here would repaint its list at pass end and lose the draws
  // recorded after this quad.
  const sg_pipeline pip = state.pip;
  const auto pass = graphics::metal_detail::g_active_pass;
  const auto scissor = graphics::metal_detail::g_pass_scissor;
  const std::uint32_t view = src.tex_view_id, sampler = src.sampler_id;
  graphics::metal_detail::queue_direct_draw(
      [pip, pass, scissor, view, sampler, params] {
        graphics::metal_detail::apply_pass_viewport(pass, scissor);
        sg_apply_pipeline(pip);
        sg_bindings bind{};
        bind.views[0] = {view};
        bind.samplers[0] = {sampler};
        sg_apply_bindings(&bind);
        sg_apply_uniforms(0, SG_RANGE(params));
        sg_apply_uniforms(1, SG_RANGE(params));
        sg_draw(0, 4, 1);
      });
  return true;
#endif
}

inline void draw_render_texture(const graphics::RenderTextureType &rt, float x,
                                float y, Color tint) {
  sg_view tv = {rt.tex_view_id};
  sg_sampler smp = {rt.sampler_id};
  float w = static_cast<float>(rt.width);
  float h = static_cast<float>(rt.height);

  sgl_enable_texture();
  sgl_texture(tv, smp);
  sgl_begin_quads();
  sgl_c4b(tint.r, tint.g, tint.b, tint.a);
  sgl_v2f_t2f(x, y, 0.0f, 0.0f);
  sgl_v2f_t2f(x + w, y, 1.0f, 0.0f);
  sgl_v2f_t2f(x + w, y + h, 1.0f, 1.0f);
  sgl_v2f_t2f(x, y + h, 0.0f, 1.0f);
  sgl_end();
  sgl_disable_texture();

  if (graphics::metal_detail::g_shader_runtime.ps1_enabled) {
    const float scan_h = static_cast<float>(rt.height);
    const float scan_w = static_cast<float>(rt.width);

    // Approximate CRT scanlines from the ps1 post-process shader.
    sgl_begin_lines();
    sgl_c4b(0, 0, 0, 24);
    for (int yy = 1; yy < rt.height; yy += 2) {
      const float py = y + static_cast<float>(yy);
      sgl_v2f(x, py);
      sgl_v2f(x + scan_w, py);
    }
    sgl_end();

    // Subtle vignette approximation: darken the edges with translucent bands.
    const float band = std::max(8.0f, std::min(scan_w, scan_h) * 0.08f);
    sgl_begin_quads();
    sgl_c4b(0, 0, 0, 26);
    // top
    sgl_v2f(x, y);
    sgl_v2f(x + scan_w, y);
    sgl_v2f(x + scan_w, y + band);
    sgl_v2f(x, y + band);
    // bottom
    sgl_v2f(x, y + scan_h - band);
    sgl_v2f(x + scan_w, y + scan_h - band);
    sgl_v2f(x + scan_w, y + scan_h);
    sgl_v2f(x, y + scan_h);
    // left
    sgl_v2f(x, y + band);
    sgl_v2f(x + band, y + band);
    sgl_v2f(x + band, y + scan_h - band);
    sgl_v2f(x, y + scan_h - band);
    // right
    sgl_v2f(x + scan_w - band, y + band);
    sgl_v2f(x + scan_w, y + band);
    sgl_v2f(x + scan_w, y + scan_h - band);
    sgl_v2f(x + scan_w - band, y + scan_h - band);
    sgl_end();
  }
}

namespace metal_rounded_detail {
inline bool fan(std::uint32_t view, std::uint32_t sampler, RectangleType dest,
                float u0, float v0, float u1, float v1,
                const std::vector<Vector2Type> &points, Color tint,
                const std::vector<Vector2Type> &texture_points = {},
                std::optional<Vector2Type> centre_texture = std::nullopt) {
  if (!view || !(dest.width > 0.f) || !(dest.height > 0.f) ||
      points.size() < 3)
    return false;
  const bool mapped = texture_points.size() == points.size();
  Vector2Type centre{};
  float signed_area = 0.f;
  RectangleType drawn{points[0].x, points[0].y, points[0].x, points[0].y};
  for (size_t i = 0; i < points.size(); ++i) {
    centre.x += points[i].x / static_cast<float>(points.size());
    centre.y += points[i].y / static_cast<float>(points.size());
    drawn.x = std::min(drawn.x, points[i].x);
    drawn.y = std::min(drawn.y, points[i].y);
    drawn.width = std::max(drawn.width, points[i].x);
    drawn.height = std::max(drawn.height, points[i].y);
    const Vector2Type a = mapped ? texture_points[i] : points[i];
    const Vector2Type b =
        mapped ? texture_points[(i + 1) % points.size()]
               : points[(i + 1) % points.size()];
    signed_area += a.x * b.y - b.x * a.y;
  }
  drawn.width -= drawn.x;
  drawn.height -= drawn.y;
  const auto ordered_index = [&](size_t i) {
    return signed_area >= 0.f ? i : points.size() - 1 - i;
  };
  const auto vertex = [&](Vector2Type at, Vector2Type texture_at) {
    sgl_v2f_t2f(at.x, at.y,
                u0 + (texture_at.x - dest.x) / dest.width * (u1 - u0),
                v0 + (texture_at.y - dest.y) / dest.height * (v1 - v0));
  };
  const auto point_vertex = [&](size_t i) {
    const size_t at = ordered_index(i);
    vertex(points[at], mapped ? texture_points[at] : points[at]);
  };
  capture::record("texture_rounded", drawn, tint);
  sgl_enable_texture();
  sgl_texture({view}, {sampler});
  sgl_begin_triangles();
  sgl_c4b(tint.r, tint.g, tint.b, tint.a);
  for (size_t i = 0; i < points.size(); ++i) {
    vertex(centre, centre_texture.value_or(centre));
    point_vertex(i);
    point_vertex((i + 1) % points.size());
  }
  sgl_end();
  sgl_disable_texture();
  return true;
}
} // namespace metal_rounded_detail

namespace metal_rounded_detail {
inline bool fan(std::uint32_t view, std::uint32_t sampler, RectangleType dest,
                float u0, float v0, float u1, float v1, float radius,
                std::bitset<4> corners, Color tint, int segments) {
  return fan(view, sampler, dest, u0, v0, u1, v1,
             rounded_rect::perimeter(dest, radius, corners, segments), tint);
}
} // namespace metal_rounded_detail

// A picture in a rounded box, in one fan. The app this replaces laid an
// image down in horizontal slices and paid for the chords a point at a
// time, visible at 2x to anybody who looked.
inline bool draw_texture_rounded(TextureType tex, RectangleType src,
                                 RectangleType dest, float radius_px,
                                 std::bitset<4> corners, Color tint,
                                 int segments = 12) {
  if (!(tex.width > 0.f) || !(tex.height > 0.f))
    return false;
  return metal_rounded_detail::fan(
      tex.view_id, tex.sampler_id, dest, src.x / tex.width,
      src.y / tex.height, (src.x + src.width) / tex.width,
      (src.y + src.height) / tex.height, radius_px, corners, tint, segments);
}

inline bool draw_render_texture_rounded(const graphics::RenderTextureType &rt,
                                        RectangleType src, RectangleType dest,
                                        float radius_px,
                                        std::bitset<4> corners, Color tint,
                                        int segments = 12) {
  if (rt.width <= 0 || rt.height <= 0)
    return false;
  return metal_rounded_detail::fan(
      rt.tex_view_id, rt.sampler_id, dest, src.x / rt.width,
      src.y / rt.height, (src.x + src.width) / rt.width,
      (src.y + src.height) / rt.height, radius_px, corners, tint, segments);
}

inline bool draw_texture_rounded(TextureType tex, RectangleType src,
                                 RectangleType dest, CornerShape shape,
                                 Color tint, int segments = 12) {
  if (!(tex.width > 0.f) || !(tex.height > 0.f))
    return false;
  return metal_rounded_detail::fan(
      tex.view_id, tex.sampler_id, dest, src.x / tex.width,
      src.y / tex.height, (src.x + src.width) / tex.width,
      (src.y + src.height) / tex.height,
      rounded_rect::perimeter(dest, shape, segments), tint);
}

inline bool draw_render_texture_rounded(const graphics::RenderTextureType &rt,
                                        RectangleType src, RectangleType dest,
                                        CornerShape shape, Color tint,
                                        int segments = 12) {
  if (rt.width <= 0 || rt.height <= 0)
    return false;
  return metal_rounded_detail::fan(
      rt.tex_view_id, rt.sampler_id, dest, src.x / rt.width,
      src.y / rt.height, (src.x + src.width) / rt.width,
      (src.y + src.height) / rt.height,
      rounded_rect::perimeter(dest, shape, segments), tint);
}

inline bool draw_render_texture_polygon(
    const graphics::RenderTextureType &rt, RectangleType src,
    RectangleType bounds, const std::vector<Vector2Type> &points, Color tint) {
  if (rt.width <= 0 || rt.height <= 0)
    return false;
  return metal_rounded_detail::fan(
      rt.tex_view_id, rt.sampler_id, bounds, src.x / rt.width,
      src.y / rt.height, (src.x + src.width) / rt.width,
      (src.y + src.height) / rt.height, points, tint);
}

inline bool draw_render_texture_polygon(
    const graphics::RenderTextureType &rt, RectangleType src,
    RectangleType bounds, const std::vector<Vector2Type> &points,
    const std::vector<Vector2Type> &texture_points,
    Vector2Type centre_texture, Color tint) {
  if (rt.width <= 0 || rt.height <= 0)
    return false;
  return metal_rounded_detail::fan(
      rt.tex_view_id, rt.sampler_id, bounds, src.x / rt.width,
      src.y / rt.height, (src.x + src.width) / rt.width,
      (src.y + src.height) / rt.height, points, tint, texture_points,
      centre_texture);
}

namespace metal_texture_detail {
inline sg_sampler sampler_for(sampling::State state, sg_wrap wrap);
inline sampling::State state_of(sg_sampler smp);
inline void flush_texture_update(std::uint32_t img_id, int w, int h);
inline sg_wrap to_sg_wrap(TextureWrap wrap);
} // namespace metal_texture_detail

inline void draw_texture_pro(TextureType tex, RectangleType src,
                             RectangleType dest, Vector2Type origin,
                             float rotation, Color tint, int filter) {
  if (tex.view_id == 0 || tex.width <= 0.0f || tex.height <= 0.0f)
    return;
  // A second update in one frame queued; the next frame's first draw is
  // where it reaches the GPU. Only a readback flushed it before, so a
  // texture updated twice and then left alone stayed a frame stale forever.
  metal_texture_detail::flush_texture_update(
      tex.img_id, static_cast<int>(tex.width), static_cast<int>(tex.height));

  // Source rect -> UV coordinates. Negative src.width/height flip the sampled
  // region, matching raylib's DrawTexturePro.
  const float u0 = src.x / tex.width;
  const float v0 = src.y / tex.height;
  const float u1 = (src.x + src.width) / tex.width;
  const float v1 = (src.y + src.height) / tex.height;

  // Rotate about the destination anchor (dest.x, dest.y); the quad is offset by
  // -origin so that `origin` names the pivot point within the destination rect
  // (matches raylib: it rotates around dest.{x,y} and subtracts origin).
  const float x = dest.x - origin.x;
  const float y = dest.y - origin.y;
  const float w = dest.width;
  const float h = dest.height;

  sg_view tv = {tex.view_id};
  sg_sampler smp = {tex.sampler_id};
  if (filter >= 0) {
    // Keyed on the whole sampling state and the wrap, not the filter alone.
    // A per-draw override used to hand back a clamped linear sampler whatever
    // the texture carried, so it quietly dropped a repeat wrap and would
    // have dropped anisotropy too. The cache is small by construction: three
    // filters, the trilinear one carrying up to sixteen levels, three wraps.
    static std::map<std::tuple<int, int, int>, sg_sampler> cache;
    const sg_wrap wrap = tex.sampler_id
                             ? sg_query_sampler_desc(smp).wrap_u
                             : SG_WRAP_CLAMP_TO_EDGE;
    sampling::State wanted = sampling::with_filter(
        tex.sampler_id ? metal_texture_detail::state_of(smp)
                       : sampling::State{},
        filter);
    if (wanted.filter == sampling::FILTER_TRILINEAR && tex.img_id &&
        sg_query_image_desc({tex.img_id}).num_mipmaps <= 1)
      wanted = {sampling::FILTER_BILINEAR, 1};
    const auto key =
        std::make_tuple(wanted.filter, wanted.anisotropy, static_cast<int>(wrap));
    auto &slot = cache[key];
    if (slot.id == 0)
      slot = metal_texture_detail::sampler_for(wanted, wrap);
    smp = slot;
  }

  push_rotation(dest.x, dest.y, rotation);
  sgl_enable_texture();
  sgl_texture(tv, smp);
  sgl_begin_quads();
  sgl_c4b(tint.r, tint.g, tint.b, tint.a);
  sgl_v2f_t2f(x, y, u0, v0);
  sgl_v2f_t2f(x + w, y, u1, v0);
  sgl_v2f_t2f(x + w, y + h, u1, v1);
  sgl_v2f_t2f(x, y + h, u0, v1);
  sgl_end();
  sgl_disable_texture();
  pop_rotation();
}

inline void draw_texture_rec(TextureType tex, RectangleType src,
                             Vector2Type pos, Color tint) {
  // raylib's DrawTextureRec == DrawTexturePro with dest at pos, dest size =
  // |src| dimensions, no origin offset, no rotation.
  RectangleType dest{pos.x, pos.y, std::abs(src.width), std::abs(src.height)};
  draw_texture_pro(tex, src, dest, Vector2Type{0.0f, 0.0f}, 0.0f, tint);
}

// Provided by capture_impl.h, compiled only under SOKOL_METAL.
#if defined(SOKOL_METAL)
extern "C" bool metal_capture_render_texture(uint32_t color_img_id,
                                             int width, int height,
                                             const char *path);
extern "C" int metal_capture_render_texture_to_memory(
    uint32_t color_img_id, int width, int height,
    uint8_t **out_data, int *out_size);
extern "C" int metal_capture_render_texture_png_to_memory(
    uint32_t color_img_id, int width, int height,
    uint8_t **out_data, int *out_size);
#endif

#ifdef AFTER_HOURS_USE_VULKAN
extern "C" bool vulkan_capture_render_texture(uint32_t color_img_id,
                                              int width, int height,
                                              const char *path);
extern "C" int vulkan_capture_render_texture_to_memory(
    uint32_t color_img_id, int width, int height,
    uint8_t **out_data, int *out_size);
extern "C" int vulkan_capture_render_texture_png_to_memory(
    uint32_t color_img_id, int width, int height,
    uint8_t **out_data, int *out_size);
#endif

inline bool capture_render_texture(const graphics::RenderTextureType &rt,
                                   const std::filesystem::path &path) {
  if (rt.color_img_id == 0)
    return false;
  (void)commit_pending_gpu_work();
#ifdef AFTER_HOURS_USE_VULKAN
  return vulkan_capture_render_texture(render_texture_capture_image_id(rt), rt.width, rt.height,
                                       path.string().c_str());
#elif defined(SOKOL_METAL)
  return metal_capture_render_texture(render_texture_capture_image_id(rt), rt.width, rt.height,
                                      path.c_str());
#else
  return false;
#endif
}

inline std::optional<RGBACapture>
capture_render_texture_rgba(const graphics::RenderTextureType &rt) {
  if (rt.color_img_id == 0)
    return {};
  (void)commit_pending_gpu_work();
#ifdef AFTER_HOURS_USE_VULKAN
  uint8_t *data = nullptr;
  int size = 0;
  if (!vulkan_capture_render_texture_to_memory(render_texture_capture_image_id(rt), rt.width,
                                               rt.height, &data, &size)) {
    return {};
  }
  const auto expected = static_cast<size_t>(rt.width) * static_cast<size_t>(rt.height) * 4;
  if (!data || size < 0 || static_cast<size_t>(size) != expected) {
    free(data);
    return std::nullopt;
  }
  RGBACapture result{rt.width, rt.height, {data, data + size}};
  free(data);
  return result;
#elif defined(SOKOL_METAL)
  uint8_t *data = nullptr;
  int size = 0;
  if (!metal_capture_render_texture_to_memory(render_texture_capture_image_id(rt), rt.width,
                                              rt.height, &data, &size)) {
    return {};
  }
  const auto expected = static_cast<size_t>(rt.width) * static_cast<size_t>(rt.height) * 4;
  if (!data || size < 0 || static_cast<size_t>(size) != expected) {
    free(data);
    return std::nullopt;
  }
  RGBACapture result{rt.width, rt.height, {data, data + size}};
  free(data);
  return result;
#else
  return std::nullopt;
#endif
}

inline std::optional<PNGCapture>
capture_render_texture_png(const graphics::RenderTextureType &rt) {
  if (rt.color_img_id == 0) return std::nullopt;
  (void)commit_pending_gpu_work();
#ifdef AFTER_HOURS_USE_VULKAN
  uint8_t *data = nullptr;
  int size = 0;
  if (!vulkan_capture_render_texture_png_to_memory(render_texture_capture_image_id(rt), rt.width,
                                                   rt.height, &data, &size))
    return std::nullopt;
  if (!data || size <= 0) {
    free(data);
    return std::nullopt;
  }
  PNGCapture result{{data, data + size}};
  free(data);
  return result;
#elif defined(SOKOL_METAL)
  uint8_t *data = nullptr;
  int size = 0;
  if (!metal_capture_render_texture_png_to_memory(render_texture_capture_image_id(rt), rt.width,
                                                 rt.height, &data, &size))
    return std::nullopt;
  if (!data || size <= 0) {
    free(data);
    return std::nullopt;
  }
  PNGCapture result{{data, data + size}};
  free(data);
  return result;
#else
  return std::nullopt;
#endif
}

inline std::vector<uint8_t>
capture_render_texture_to_memory(const graphics::RenderTextureType &rt) {
  auto result = capture_render_texture_png(rt);
  if (!result) return {};
  return std::move(result->bytes);
}

inline std::vector<uint8_t> capture_screen_to_memory() {
  log_warn("capture_screen_to_memory: use capture_render_texture_to_memory "
           "with an offscreen render texture instead");
  return {};
}

inline constexpr int TEXTURE_FILTER_POINT = sampling::FILTER_POINT;
inline constexpr int TEXTURE_FILTER_BILINEAR = sampling::FILTER_BILINEAR;
inline constexpr int TEXTURE_FILTER_TRILINEAR = sampling::FILTER_TRILINEAR;
inline constexpr int TEXTURE_WRAP_REPEAT = 0;
inline constexpr int TEXTURE_WRAP_CLAMP = 1;
inline constexpr int TEXTURE_WRAP_MIRROR_REPEAT = 2;

namespace metal_texture_detail {

inline sg_wrap to_sg_wrap(TextureWrap wrap) {
  return wrap == TextureWrap::Repeat         ? SG_WRAP_REPEAT
         : wrap == TextureWrap::MirrorRepeat ? SG_WRAP_MIRRORED_REPEAT
                                             : SG_WRAP_CLAMP_TO_EDGE;
}

// One place builds a texture sampler, from a state sampling:: has already
// made legal. Point is nearest on every axis, which it was not: the old
// mapping only looked at the mipmap filter, so pixel art got bilinear.
inline sg_sampler sampler_for(sampling::State state, sg_wrap wrap) {
  sg_sampler_desc sd{};
  const bool point = state.filter == sampling::FILTER_POINT;
  sd.min_filter = point ? SG_FILTER_NEAREST : SG_FILTER_LINEAR;
  sd.mag_filter = point ? SG_FILTER_NEAREST : SG_FILTER_LINEAR;
  sd.mipmap_filter = state.filter == sampling::FILTER_TRILINEAR
                         ? SG_FILTER_LINEAR
                         : SG_FILTER_NEAREST;
  sd.max_anisotropy = static_cast<uint32_t>(state.anisotropy);
  sd.wrap_u = wrap;
  sd.wrap_v = wrap;
  sd.label = "tex-sampler";
  return sg_make_sampler(&sd);
}

// Mip texels this backend has computed on the CPU, ever. The number a
// texture that never minifies should not move, and the one a rect update
// should move by the rect rather than by the texture.
inline std::uint64_t &mip_texels_built() {
  static std::uint64_t texels = 0;
  return texels;
}

inline void box_texel(const unsigned char *prev, int pw, int ph, int x, int y,
                      unsigned char *out) {
  const int x0 = std::min(x * 2, pw - 1), x1 = std::min(x * 2 + 1, pw - 1);
  const int y0 = std::min(y * 2, ph - 1), y1 = std::min(y * 2 + 1, ph - 1);
  for (int c = 0; c < 4; c++) {
    const int sum = prev[(static_cast<size_t>(y0) * pw + x0) * 4 + c] +
                    prev[(static_cast<size_t>(y0) * pw + x1) * 4 + c] +
                    prev[(static_cast<size_t>(y1) * pw + x0) * 4 + c] +
                    prev[(static_cast<size_t>(y1) * pw + x1) * 4 + c];
    out[c] = static_cast<unsigned char>((sum + 2) / 4);
  }
}

// The state a live sampler carries, read back off the GPU object rather than
// remembered beside it. A side table would have to survive unload, a copied
// handle and a texture someone else built; sokol already knows.
inline sampling::State state_of(sg_sampler smp) {
  if (smp.id == 0)
    return {};
  const sg_sampler_desc sd = sg_query_sampler_desc(smp);
  const int filter = sd.mag_filter == SG_FILTER_NEAREST
                         ? sampling::FILTER_POINT
                     : sd.mipmap_filter == SG_FILTER_LINEAR
                         ? sampling::FILTER_TRILINEAR
                         : sampling::FILTER_BILINEAR;
  return {filter, sampling::clamp_anisotropy(
                      static_cast<int>(sd.max_anisotropy))};
}

inline sg_sampler make_sampler_for_filter(int filter,
                                          sg_wrap wrap = SG_WRAP_CLAMP_TO_EDGE) {
  return sampler_for(sampling::from_filter(filter), wrap);
}

// Box-filter mip chain for a tightly-packed RGBA8 buffer, smallest level last.
// sokol has no runtime mipmap generation -- levels have to be supplied at image
// creation -- so without this a minified texture samples the full-res level and
// thin high-contrast detail aliases.
inline std::vector<std::vector<unsigned char>>
build_mip_chain(const unsigned char *rgba, int w, int h) {
  std::vector<std::vector<unsigned char>> levels;
  int pw = w, ph = h;
  const unsigned char *prev = rgba;
  while (pw > 1 || ph > 1) {
    const int nw = pw > 1 ? pw / 2 : 1;
    const int nh = ph > 1 ? ph / 2 : 1;
    std::vector<unsigned char> next(static_cast<size_t>(nw) * nh * 4);
    for (int y = 0; y < nh; y++)
      for (int x = 0; x < nw; x++)
        box_texel(prev, pw, ph, x, y,
                  next.data() + (static_cast<size_t>(y) * nw + x) * 4);
    mip_texels_built() += static_cast<std::uint64_t>(nw) * nh;
    levels.push_back(std::move(next));
    prev = levels.back().data();
    pw = nw;
    ph = nh;
  }
  return levels;
}

// Only the texels a changed rectangle can reach, level by level. Each
// level's rectangle is the previous one's halved, so an 8x8 edit in a
// 512 texture costs 16 + 4 + 1 + ... texels instead of a third of the
// texture. The upload is still whole -- sg_update_image rewrites an image,
// not a region -- but the CPU work the gap measured is the building.
inline void rebuild_mips_region(
    const std::vector<std::uint8_t> &pixels,
    std::vector<std::vector<unsigned char>> &mips, int w, int h, int rx,
    int ry, int rw, int rh) {
  const unsigned char *prev = pixels.data();
  int pw = w, ph = h;
  int x0 = rx, y0 = ry, x1 = rx + rw - 1, y1 = ry + rh - 1;
  for (auto &level : mips) {
    const int nw = pw > 1 ? pw / 2 : 1;
    const int nh = ph > 1 ? ph / 2 : 1;
    x0 = std::clamp(x0 / 2, 0, nw - 1);
    x1 = std::clamp(x1 / 2, 0, nw - 1);
    y0 = std::clamp(y0 / 2, 0, nh - 1);
    y1 = std::clamp(y1 / 2, 0, nh - 1);
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x)
        box_texel(prev, pw, ph, x, y,
                  level.data() + (static_cast<size_t>(y) * nw + x) * 4);
    mip_texels_built() +=
        static_cast<std::uint64_t>(x1 - x0 + 1) * (y1 - y0 + 1);
    prev = level.data();
    pw = nw;
    ph = nh;
  }
}

// sokol allows one sg_update_image per image per frame
// (VALIDATE_UPDIMG_ONCE). Updates beyond the first in a frame queue
// their full merged pixels here and flush on the next frame's draw or
// readback; readbacks serve queued pixels directly so same-frame
// update->readback still observes the new data.
//
// A mipped dynamic texture also keeps its pixels and chain here. That is
// a third again of the texture in CPU memory, and it is what lets a rect
// update rebuild the rect instead of reading the texture back off the GPU
// and rebuilding everything. A texture with no mips keeps nothing.
struct TextureUpdateState {
  std::uint32_t last_frame = ~0u;
  std::vector<std::uint8_t> pending;
  bool has_pending = false;
  TextureOptions options{};
  bool known = false;
  std::vector<std::uint8_t> pixels;
  std::vector<std::vector<unsigned char>> mips;
};
inline std::unordered_map<std::uint32_t, TextureUpdateState> &
texture_update_state() {
  static std::unordered_map<std::uint32_t, TextureUpdateState> state;
  return state;
}

inline void upload_image(std::uint32_t img_id, const std::uint8_t *pixels,
                         const std::vector<std::vector<unsigned char>> &mips,
                         int w, int h) {
  sg_image_data data{};
  data.mip_levels[0].ptr = pixels;
  data.mip_levels[0].size =
      static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
  for (size_t i = 0; i < mips.size(); i++) {
    data.mip_levels[i + 1].ptr = mips[i].data();
    data.mip_levels[i + 1].size = mips[i].size();
  }
  sg_update_image(sg_image{img_id}, &data);
}

inline void flush_texture_update(std::uint32_t img_id, int w, int h) {
  auto &state = texture_update_state();
  auto it = state.find(img_id);
  if (it == state.end() || !it->second.has_pending)
    return;
  if (it->second.last_frame == graphics::metal_detail::g_frame_index)
    return;
  // The chain was rebuilt when the update landed, rect and all; flushing
  // used to build it again from the merged pixels.
  if (!it->second.pixels.empty())
    upload_image(img_id, it->second.pixels.data(), it->second.mips, w, h);
  else
    upload_image(img_id, it->second.pending.data(), {}, w, h);
  it->second.last_frame = graphics::metal_detail::g_frame_index;
  it->second.has_pending = false;
  it->second.pending.clear();
}

// Upload a tightly-packed RGBA8 pixel buffer to a new immutable GPU image and
// build the matching view + sampler. Shared by load_texture and
// load_texture_with_color_key. Returns an empty TextureType on failure.
inline TextureType load_texture_from_pixels(const unsigned char *rgba, int w,
                                            int h, TextureOptions wanted,
                                            bool dynamic = false) {
  const TextureOptions options = texture_option_detail::resolved(wanted);
  if (rgba == nullptr || w <= 0 || h <= 0) {
    log_error("load_texture_from_pixels: invalid pixel data ({}x{})", w, h);
    return TextureType{};
  }

  sg_image_desc id{};
  // Dynamic images take their pixels via sg_update_image below; immutable
  // images bake them in at creation. from_rgba textures are dynamic so
  // update_texture_rgba can rewrite them (raylib textures always can).
  id.usage.immutable = !dynamic;
  id.usage.dynamic_update = dynamic;
  id.width = w;
  id.height = h;
  id.pixel_format = SG_PIXELFORMAT_RGBA8;
  id.data.mip_levels[0].ptr = rgba;
  id.data.mip_levels[0].size =
      static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
  const auto mips = options.mipmaps
                        ? build_mip_chain(rgba, w, h)
                        : std::vector<std::vector<unsigned char>>{};
  id.num_mipmaps = 1 + static_cast<int>(mips.size());
  // Dynamic images cannot be initialized with data
  // (VALIDATE_IMAGEDESC_DYNAMIC_NO_DATA): their pixels go up through
  // sg_update_image right after creation, recorded against the current
  // frame so a same-frame update queues instead of double-updating.
  if (!dynamic) {
    for (size_t i = 0; i < mips.size(); i++) {
      id.data.mip_levels[i + 1].ptr = mips[i].data();
      id.data.mip_levels[i + 1].size = mips[i].size();
    }
  } else {
    id.data = sg_image_data{};
  }
  id.label = "tex-image";
  sg_image img = sg_make_image(&id);
  if (dynamic && sg_query_image_state(img) == SG_RESOURCESTATE_VALID) {
    sg_image_data data{};
    data.mip_levels[0].ptr = rgba;
    data.mip_levels[0].size =
        static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
    for (size_t i = 0; i < mips.size(); i++) {
      data.mip_levels[i + 1].ptr = mips[i].data();
      data.mip_levels[i + 1].size = mips[i].size();
    }
    sg_update_image(img, &data);
    auto &state = texture_update_state()[img.id];
    state.last_frame = graphics::metal_detail::g_frame_index;
    state.options = options;
    state.known = true;
    if (options.mipmaps) {
      state.pixels.assign(rgba, rgba + static_cast<size_t>(w) * h * 4);
      state.mips = mips;
    }
  }
  if (sg_query_image_state(img) != SG_RESOURCESTATE_VALID) {
    // Image creation failed (e.g. GPU OOM or sokol image pool exhausted).
    // Bail before making the view/sampler — otherwise those GPU objects leak
    // (the caller gets an empty TextureType and won't unload_texture it).
    log_error("load_texture_from_pixels: sg_make_image failed ({}x{})", w, h);
    sg_destroy_image(img); // safe on a failed image; frees the pool slot
    return TextureType{};
  }

  sg_view_desc vd{};
  vd.texture.image = img;
  vd.label = "tex-view";
  sg_view view = sg_make_view(&vd);
  if (sg_query_view_state(view) != SG_RESOURCESTATE_VALID) {
    log_error("load_texture_from_pixels: sg_make_view failed ({}x{})", w, h);
    sg_destroy_view(view);
    sg_destroy_image(img);
    return TextureType{};
  }

  sg_sampler smp =
      sampler_for({static_cast<int>(options.filter), options.anisotropy},
                  to_sg_wrap(options.wrap));
  // Checked like the image and the view. Without this a texture past the
  // sampler pool came back with a real width, real height, valid image and
  // view ids and sampler_id 0, which every "did it load?" a caller can write
  // reads as success.
  if (smp.id == 0) {
    log_error("load_texture_from_pixels: sg_make_sampler failed ({}x{}); the "
              "sampler pool is full, raise AFTERHOURS_SG_SAMPLER_POOL_SIZE",
              w, h);
    sg_destroy_view(view);
    sg_destroy_image(img);
    return TextureType{};
  }

  TextureType tex{};
  tex.width = static_cast<float>(w);
  tex.height = static_cast<float>(h);
  tex.img_id = img.id;
  tex.view_id = view.id;
  tex.sampler_id = smp.id;
  tex.options = options;
  render_counters::note_create();
  return tex;
}

inline TextureType load_texture_from_pixels(const unsigned char *rgba, int w,
                                            int h,
                                            int filter = TEXTURE_FILTER_TRILINEAR,
                                            bool dynamic = false) {
  const sampling::State state = sampling::from_filter(filter);
  return load_texture_from_pixels(
      rgba, w, h,
      TextureOptions{true, static_cast<TextureFilter>(state.filter),
                     TextureWrap::Clamp, state.anisotropy},
      dynamic);
}

} // namespace metal_texture_detail

inline TextureType load_texture(const char *path, TextureOptions options) {
  int w = 0, h = 0, comp = 0;
  // Force 4 channels (RGBA8) to match the fixed pixel format below.
  unsigned char *pixels = stbi_load(path, &w, &h, &comp, 4);
  if (pixels == nullptr) {
    log_error("load_texture: failed to load '{}': {}", path,
              stbi_failure_reason());
    return TextureType{};
  }
  TextureType tex = metal_texture_detail::load_texture_from_pixels(
      pixels, w, h, options, /*dynamic=*/true);
  stbi_image_free(pixels);
  return tex;
}

// Trilinear by default. The chain was always built here, so blending
// between levels costs a little bandwidth and no memory, where the
// nearest level flips sharpness wherever the chosen level changes.
inline TextureType load_texture(const char *path) {
  return load_texture(path, TextureOptions{true, TextureFilter::Trilinear,
                                           TextureWrap::Clamp});
}

// sg_make_* is only valid once the backend is initialized.
inline bool texture_is_usable() {
  return graphics::metal_detail::g_initialized;
}

inline TextureType load_texture_from_rgba(const std::uint8_t *rgba, int w,
                                          int h, TextureOptions options) {
  if (rgba == nullptr || w <= 0 || h <= 0) {
    log_error("load_texture_from_rgba: invalid pixel data ({}x{})", w, h);
    std::abort();
  }
  return metal_texture_detail::load_texture_from_pixels(rgba, w, h, options,
                                                        /*dynamic=*/true);
}

inline TextureType load_texture_from_rgba(const std::uint8_t *rgba, int w,
                                          int h,
                                          int filter = TEXTURE_FILTER_TRILINEAR) {
  const sampling::State state = sampling::from_filter(filter);
  return load_texture_from_rgba(
      rgba, w, h,
      TextureOptions{true, static_cast<TextureFilter>(state.filter),
                     TextureWrap::Clamp, state.anisotropy});
}

// What the texture was created for, what the GPU holds, and how much mip
// building this backend has done on the CPU.
inline TextureOptions texture_options(const TextureType &texture) {
  TextureOptions options = texture.options;
  if (texture.img_id)
    options.mipmaps =
        sg_query_image_desc({texture.img_id}).num_mipmaps > 1;
  return options;
}
inline int texture_mip_levels(const TextureType &texture) {
  return texture.img_id ? sg_query_image_desc({texture.img_id}).num_mipmaps
                        : 0;
}
inline std::uint64_t texture_mip_texels_built() {
  return metal_texture_detail::mip_texels_built();
}

inline std::optional<RGBACapture>
read_texture_rgba(TextureType texture,
                  std::optional<RectangleType> rect = std::nullopt,
                  bool flip = false) {
  if (texture.img_id == 0)
    return std::nullopt;
  const int w = static_cast<int>(texture.width);
  const int h = static_cast<int>(texture.height);
  uint8_t *data = nullptr;
  int size = 0;
#ifdef AFTER_HOURS_USE_VULKAN
  if (!vulkan_capture_render_texture_to_memory(texture.img_id, w, h, &data,
                                                &size))
    return std::nullopt;
#elif defined(SOKOL_METAL)
  if (!metal_capture_render_texture_to_memory(texture.img_id, w, h, &data,
                                              &size))
    return std::nullopt;
#else
  return std::nullopt;
#endif
  const auto expected = static_cast<size_t>(w) * static_cast<size_t>(h) * 4;
  if (!data || size < 0 || static_cast<size_t>(size) != expected) {
    free(data);
    return std::nullopt;
  }
  RGBACapture result{w, h, {data, data + size}};
  free(data);
  {
    auto &state = metal_texture_detail::texture_update_state()[texture.img_id];
    if (state.has_pending &&
        state.pending.size() == static_cast<size_t>(w) * h * 4)
      result.pixels = state.pending;
    metal_texture_detail::flush_texture_update(texture.img_id, w, h);
  }
  if (rect) {
    if (rect->x < 0 || rect->y < 0 || rect->width <= 0 || rect->height <= 0 ||
        rect->x + rect->width > w || rect->y + rect->height > h)
      return std::nullopt;
    RGBACapture cropped{static_cast<int>(rect->width),
                        static_cast<int>(rect->height), {}};
    cropped.pixels.resize(static_cast<size_t>(cropped.width) *
                          static_cast<size_t>(cropped.height) * 4);
    for (int y = 0; y < cropped.height; y++) {
      const size_t src = (static_cast<size_t>(rect->y + y) *
                              static_cast<size_t>(w) +
                          static_cast<size_t>(rect->x)) *
                         4;
      std::copy(result.pixels.begin() + src,
                result.pixels.begin() + src +
                    static_cast<size_t>(cropped.width) * 4,
                cropped.pixels.begin() +
                    static_cast<size_t>(y) *
                        static_cast<size_t>(cropped.width) * 4);
    }
    result = std::move(cropped);
  }
  if (flip) {
    const size_t row = static_cast<size_t>(result.width) * 4;
    for (int y = 0; y < result.height / 2; y++)
      std::swap_ranges(result.pixels.begin() + y * row,
                       result.pixels.begin() + (y + 1) * row,
                       result.pixels.begin() +
                           static_cast<size_t>(result.height - 1 - y) * row);
  }
  return result;
}

inline bool update_texture_rgba(TextureType texture,
                                std::span<const uint8_t> rgba,
                                std::optional<RectangleType> rect = std::nullopt) {
  if (texture.img_id == 0)
    return false;
  const int w = static_cast<int>(texture.width);
  const int h = static_cast<int>(texture.height);
  int uw = w, uh = h;
  if (rect) {
    if (rect->x < 0 || rect->y < 0 || rect->width <= 0 || rect->height <= 0 ||
        rect->x + rect->width > w || rect->y + rect->height > h)
      return false;
    uw = static_cast<int>(rect->width);
    uh = static_cast<int>(rect->height);
  }
  if (rgba.size() < static_cast<size_t>(uw) * static_cast<size_t>(uh) * 4)
    return false;

  sg_image img{texture.img_id};
  if (!sg_query_image_desc(img).usage.dynamic_update) {
    // Foreign immutable image (not created by our loaders, which are
    // dynamic): sokol cannot rewrite it in place. Fail loud rather than
    // swapping ids under the caller's handle.
    log_error("update_texture_rgba: texture {} is immutable; recreate it "
              "with load_texture_from_rgba to update it",
              texture.img_id);
    return false;
  }

  auto &state = metal_texture_detail::texture_update_state()[texture.img_id];
  if (!state.known) {
    // Somebody else's image: the GPU knows whether it has a chain, even
    // if the handle was assembled by hand.
    state.options = texture_options(texture);
    state.known = true;
  }
  const auto merge = [&](std::vector<std::uint8_t> &full) {
    for (int y = 0; y < uh; y++) {
      const size_t dst =
          (static_cast<size_t>(rect->y + y) * static_cast<size_t>(w) +
           static_cast<size_t>(rect->x)) *
          4;
      std::copy(rgba.begin() + static_cast<size_t>(y) * uw * 4,
                rgba.begin() + static_cast<size_t>(y + 1) * uw * 4,
                full.begin() + dst);
    }
  };

  std::vector<uint8_t> uncached;
  const uint8_t *pixels = rgba.data();
  if (state.options.mipmaps) {
    if (state.pixels.empty()) {
      // No chain kept -- a foreign image, or one whose first update this
      // is. One readback and one whole build, then it is kept.
      if (rect) {
        if (state.has_pending) {
          state.pixels = state.pending;
        } else {
          auto current = read_texture_rgba(texture);
          if (!current)
            return false;
          state.pixels = std::move(current->pixels);
        }
        merge(state.pixels);
      } else {
        state.pixels.assign(rgba.begin(),
                            rgba.begin() + static_cast<size_t>(w) * h * 4);
      }
      state.mips =
          metal_texture_detail::build_mip_chain(state.pixels.data(), w, h);
    } else if (rect) {
      merge(state.pixels);
      metal_texture_detail::rebuild_mips_region(
          state.pixels, state.mips, w, h, static_cast<int>(rect->x),
          static_cast<int>(rect->y), uw, uh);
    } else {
      state.pixels.assign(rgba.begin(),
                          rgba.begin() + static_cast<size_t>(w) * h * 4);
      state.mips =
          metal_texture_detail::build_mip_chain(state.pixels.data(), w, h);
    }
    pixels = state.pixels.data();
  } else if (rect) {
    // sg_update_image rewrites the whole image, so a rect update merges
    // into the current pixels first. No chain is kept for a texture with
    // no mips, so this is the readback it always was.
    if (state.has_pending) {
      uncached = state.pending;
    } else {
      auto current = read_texture_rgba(texture);
      if (!current)
        return false;
      uncached = std::move(current->pixels);
    }
    merge(uncached);
    pixels = uncached.data();
  }

  if (state.last_frame == graphics::metal_detail::g_frame_index) {
    state.pending.assign(pixels, pixels + static_cast<size_t>(w) * h * 4);
    state.has_pending = true;
    return true;
  }
  metal_texture_detail::upload_image(texture.img_id, pixels, state.mips, w, h);
  state.last_frame = graphics::metal_detail::g_frame_index;
  state.has_pending = false;
  state.pending.clear();
  return true;
}
inline void unload_texture(TextureType &texture) {
  // Post-shutdown (an OwnedTexture outliving graphics::shutdown): the GPU is
  // gone, so there is nothing to release; clear the handle instead of
  // aborting inside sokol.
  if (!sg_isvalid()) {
    texture = TextureType{};
    return;
  }
  if (texture.view_id)
    sg_destroy_view({texture.view_id});
  if (texture.sampler_id)
    sg_destroy_sampler({texture.sampler_id});
  if (texture.img_id) {
    // The kept chain goes with it, or a reused image id would inherit
    // another texture's pixels.
    metal_texture_detail::texture_update_state().erase(texture.img_id);
    sg_destroy_image({texture.img_id});
  }
  texture = TextureType{};
}

inline void gen_texture_mipmaps(TextureType &texture) {
  if (!texture.img_id || texture_mip_levels(texture) > 1)
    return;
  // A sokol image's levels are fixed at creation, so this cannot be the
  // no-op it was when every texture had a chain.
  log_error("gen_texture_mipmaps: this texture was created without mips "
            "and a sokol image cannot grow them; recreate it with "
            "TextureOptions with mipmaps = true");
}

namespace metal_texture_detail {
// Recreate the sampler in a new state, keeping the wrap. The old sampler is
// destroyed to avoid leaking a GPU sampler object.
inline void resample(TextureType &texture, sampling::State wanted) {
  // Levels are fixed at creation here, so a texture created without mips
  // cannot grow trilinear or anisotropy later.
  if (wanted.filter == sampling::FILTER_TRILINEAR && texture.img_id &&
      sg_query_image_desc({texture.img_id}).num_mipmaps <= 1)
    wanted = {sampling::FILTER_BILINEAR, 1};
  sg_wrap wrap = SG_WRAP_CLAMP_TO_EDGE;
  if (texture.sampler_id) {
    wrap = sg_query_sampler_desc({texture.sampler_id}).wrap_u;
    if (state_of({texture.sampler_id}) == wanted)
      return;
    sg_destroy_sampler({texture.sampler_id});
  }
  texture.sampler_id = sampler_for(wanted, wrap).id;
  texture.options.filter = static_cast<TextureFilter>(wanted.filter);
  texture.options.anisotropy = wanted.anisotropy;
  if (auto it = texture_update_state().find(texture.img_id);
      it != texture_update_state().end()) {
    it->second.options.filter = texture.options.filter;
    it->second.options.anisotropy = wanted.anisotropy;
  }
}
} // namespace metal_texture_detail

// Filter and anisotropy can't be set independently, because sokol requires
// linear min, mag and mipmap for any anisotropy above 1. So asking for
// trilinear keeps the anisotropy you had, asking for point or bilinear turns
// it off -- you just asked for the thing it can't coexist with -- and asking
// for anisotropy promotes the filter to trilinear. texture_anisotropy() and
// texture_filter() read the live sampler, so none of that is silent if you
// want to check. texture_sampling.h has the policy on its own.
inline void set_texture_filter(TextureType &texture, int filter) {
  if (texture.img_id == 0)
    return;
  metal_texture_detail::resample(
      texture, sampling::with_filter(
                   metal_texture_detail::state_of({texture.sampler_id}),
                   filter));
}

// 1 is off, 16 is the ceiling both backends can ask for. The hardware clamps
// again underneath, since neither sokol nor raylib will tell us the device's
// own limit.
inline void set_texture_anisotropy(TextureType &texture, int anisotropy) {
  if (texture.img_id == 0)
    return;
  metal_texture_detail::resample(
      texture, sampling::with_anisotropy(
                   metal_texture_detail::state_of({texture.sampler_id}),
                   anisotropy));
}

inline int texture_anisotropy(const TextureType &texture) {
  return metal_texture_detail::state_of({texture.sampler_id}).anisotropy;
}

inline int texture_filter(const TextureType &texture) {
  return metal_texture_detail::state_of({texture.sampler_id}).filter;
}

inline void set_texture_wrap(TextureType &texture, int wrap) {
  if (texture.img_id == 0 || texture.sampler_id == 0)
    return;
  sg_sampler_desc sd = sg_query_sampler_desc({texture.sampler_id});
  sd.wrap_u = sd.wrap_v = wrap == TEXTURE_WRAP_REPEAT ? SG_WRAP_REPEAT
                          : wrap == TEXTURE_WRAP_MIRROR_REPEAT
                              ? SG_WRAP_MIRRORED_REPEAT
                              : SG_WRAP_CLAMP_TO_EDGE;
  sg_destroy_sampler({texture.sampler_id});
  texture.sampler_id = sg_make_sampler(&sd).id;
  texture.options.wrap = static_cast<TextureWrap>(wrap);
  if (auto it = metal_texture_detail::texture_update_state().find(texture.img_id);
      it != metal_texture_detail::texture_update_state().end())
    it->second.options.wrap = texture.options.wrap;
}

inline void draw_fps(int x, int y) {
  const int fps = static_cast<int>(std::lround(graphics::get_fps()));
  const Color color = fps >= 30   ? Color{0, 158, 47, 255}
                      : fps >= 15 ? Color{255, 161, 0, 255}
                                  : Color{230, 41, 55, 255};
  char text[16];
  std::snprintf(text, sizeof(text), "%2i FPS", fps);
  draw_text(text, static_cast<float>(x), static_cast<float>(y), 20.f, color);
}

inline TextureType
load_texture_with_color_key(const char *path, const Color key,
                           const Color replacement,
                           int filter = TEXTURE_FILTER_TRILINEAR) {
  int w = 0, h = 0, comp = 0;
  unsigned char *pixels = stbi_load(path, &w, &h, &comp, 4);
  if (pixels == nullptr) {
    log_error("load_texture_with_color_key: failed to load '{}': {}", path,
              stbi_failure_reason());
    return TextureType{};
  }
  // Exact-match replace of `key` with `replacement` across the RGBA buffer,
  // matching raylib's ImageColorReplace behavior.
  const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
  for (size_t i = 0; i < count; ++i) {
    unsigned char *px = pixels + i * 4;
    if (px[0] == key.r && px[1] == key.g && px[2] == key.b && px[3] == key.a) {
      px[0] = replacement.r;
      px[1] = replacement.g;
      px[2] = replacement.b;
      px[3] = replacement.a;
    }
  }
  TextureType tex =
      metal_texture_detail::load_texture_from_pixels(pixels, w, h, filter,
                                                     /*dynamic=*/true);
  stbi_image_free(pixels);
  return tex;
}


namespace detail_lowlevel {
void apply_state_pipeline();

// Depth/cull state rides the blend pipeline cache: every combination of
// (blend, depth test, depth write, culling) is its own sgl pipeline.
struct GlState {
  // Off until a low-level caller asks: an ordinary 2D blend change must
  // not load a depth-testing pipeline whose first quad occludes the rest.
  bool depth_test = false;
  bool depth_write = false;
  bool culling = false;
  // False until a low-level depth/cull call asks for this state. Ordinary
  // 2D drawing must not inherit it merely because the blend changed: the
  // depth test below is LESS with writes on, every 2D draw shares a z, and
  // an offscreen layer's clear quad therefore occluded the whole layer.
  bool engaged = false;
};
inline GlState &gl_state() {
  static GlState s;
  return s;
}

inline sgl_pipeline state_pipeline() {
  const GlState &st = gl_state();
  const blend::Mode mode = blend::current();
  const blend::Separate sep = blend::current_separate();
  // Keyed by sgl context too: sgl_make_pipeline fills the desc's formats
  // and sample count from the current context, so a pipeline created for
  // the swapchain context is invalid inside an MSAA render texture.
  const std::string key =
      graphics::metal_detail::separate_key(sep) + "|" +
      std::to_string(static_cast<int>(mode)) + "|" +
      (st.depth_test ? "1" : "0") + (st.depth_write ? "1" : "0") +
      (st.culling ? "1" : "0") + "|" +
      std::to_string(sgl_get_context().id);
  auto &cache = graphics::metal_detail::separate_pipelines();
  const auto found = cache.find(key);
  if (found != cache.end())
    return found->second;
  sg_pipeline_desc d{};
  d.colors[0].write_mask = SG_COLORMASK_RGBA;
  d.colors[0].blend.enabled = true;
  d.colors[0].write_mask = SG_COLORMASK_RGBA;
  using graphics::metal_detail::to_sg_equation;
  using graphics::metal_detail::to_sg_factor;
  if (mode == blend::Mode::CustomSeparate) {
    d.colors[0].blend.src_factor_rgb = to_sg_factor(sep.src_rgb);
    d.colors[0].blend.dst_factor_rgb = to_sg_factor(sep.dst_rgb);
    d.colors[0].blend.src_factor_alpha = to_sg_factor(sep.src_alpha);
    d.colors[0].blend.dst_factor_alpha = to_sg_factor(sep.dst_alpha);
    d.colors[0].blend.op_rgb = to_sg_equation(sep.rgb_eq);
    d.colors[0].blend.op_alpha = to_sg_equation(sep.alpha_eq);
  } else if (mode == blend::Mode::Additive) {
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE;
  } else if (mode == blend::Mode::Multiplied) {
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_DST_COLOR;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_DST_ALPHA;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  } else if (mode == blend::Mode::AlphaPremultiply) {
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  } else {
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  }
  d.depth.pixel_format = SG_PIXELFORMAT_DEPTH_STENCIL;
  d.depth.compare = st.depth_test ? SG_COMPAREFUNC_LESS : SG_COMPAREFUNC_ALWAYS;
  // GL doesn't update the depth buffer while the test is off, whatever
  // the mask says. Without this a clear quad drawn after
  // disable_depth_test() writes depth 0.5 across the target and the
  // scene that re-enables the test fails against its own background.
  d.depth.write_enabled = st.depth_test && st.depth_write;
  d.cull_mode = st.culling ? SG_CULLMODE_BACK : SG_CULLMODE_NONE;
  const sgl_pipeline pip = sgl_make_pipeline(&d);
  cache.emplace(key, pip);
  return pip;
}

inline sgl_pipeline current_blend_pipeline() {
  return gl_state().engaged ? state_pipeline()
                             : graphics::metal_detail::blend_pipeline_2d();
}

inline void apply_state_pipeline() {
  graphics::metal_detail::ensure_sokol_gl_and_fonts();
  gl_state().engaged = true;
  sgl_load_pipeline(state_pipeline());
}

inline void backend_matrix_mode(MatrixMode mode) {
  graphics::metal_detail::ensure_sokol_gl_and_fonts();
  switch (mode) {
  case MatrixMode::Modelview: sgl_matrix_mode_modelview(); break;
  case MatrixMode::Projection: sgl_matrix_mode_projection(); break;
  case MatrixMode::Texture: sgl_matrix_mode_texture(); break;
  }
}
inline void backend_push_matrix() {
  graphics::metal_detail::ensure_sokol_gl_and_fonts(); sgl_push_matrix(); }
inline void backend_pop_matrix() {
  graphics::metal_detail::ensure_sokol_gl_and_fonts(); sgl_pop_matrix(); }
inline void backend_load_identity() {
  graphics::metal_detail::ensure_sokol_gl_and_fonts(); sgl_load_identity(); }
inline void backend_load_matrix(MatrixType m) {
  graphics::metal_detail::ensure_sokol_gl_and_fonts();
  const float matf[16] = {m.m0, m.m1, m.m2, m.m3, m.m4, m.m5, m.m6, m.m7,
                          m.m8, m.m9, m.m10, m.m11, m.m12, m.m13, m.m14, m.m15};
  sgl_load_matrix(matf);
}
inline void backend_mult_matrix(MatrixType m) {
  graphics::metal_detail::ensure_sokol_gl_and_fonts();
  const float matf[16] = {m.m0, m.m1, m.m2, m.m3, m.m4, m.m5, m.m6, m.m7,
                          m.m8, m.m9, m.m10, m.m11, m.m12, m.m13, m.m14, m.m15};
  sgl_mult_matrix(matf);
}
inline MatrixType backend_get_matrix_modelview() {
  return state().modelview[state().mv_i];
}
inline MatrixType backend_get_matrix_projection() {
  return state().projection[state().proj_i];
}
inline MatrixType backend_get_matrix_transform() {
  return matrix_multiply(state().modelview[state().mv_i],
                         state().projection[state().proj_i]);
}
inline void backend_set_clip_planes(float, float) {}
inline void backend_set_clear_color(Color) {}
inline void backend_clear_screen_buffers(Color color) {
  // No pass-level clear mid-frame: paint the viewport with the color.
  const float w = static_cast<float>(graphics::get_screen_width());
  const float h = static_cast<float>(graphics::get_screen_height());
  draw_rectangle(RectangleType{0, 0, w, h}, color);
}
inline bool backend_clear_depth() {
  // sokol_gfx clears depth only in a pass action, and this backend draws a
  // frame as one pass whose attachments it doesn't keep around to reopen.
  // Splitting the pass is the real fix and it's a bigger change than a
  // view model should smuggle in, so this refuses out loud rather than
  // letting a hand clip into a wall it was promised it wouldn't. A render
  // texture pass does clear depth when it begins, which is the workaround
  // meanwhile: draw the view model in its own target and composite it.
  warn_once(0, "@notimplemented clear_depth: sokol can't clear depth "
               "mid-pass, so a view model here shares the world's depth");
  return false;
}
inline bool &backend_in_begin() {
  static bool in_begin = false;
  return in_begin;
}
inline void backend_begin_draw(DrawMode mode) {
  graphics::metal_detail::ensure_sokol_gl_and_fonts();
  backend_in_begin() = true;
  switch (mode) {
  case DrawMode::Points: sgl_begin_points(); break;
  case DrawMode::Lines: sgl_begin_lines(); break;
  case DrawMode::LineStrip: sgl_begin_line_strip(); break;
  case DrawMode::Triangles: sgl_begin_triangles(); break;
  case DrawMode::TriangleStrip: sgl_begin_triangle_strip(); break;
  case DrawMode::Quads: sgl_begin_quads(); break;
  }
}
inline void backend_end_draw() {
  if (backend_in_begin()) {
    sgl_end();
    backend_in_begin() = false;
  }
}
inline void backend_vertex3f(float x, float y, float z) { sgl_v3f(x, y, z); }
inline void backend_tex_coord2f(float u, float v) {
  sgl_t2f(u, v);
}
inline void backend_color4ub(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                             std::uint8_t a) {
  sgl_c4b(r, g, b, a);
}
inline void backend_normal3f(float, float, float) {}
inline void backend_set_draw_texture(TextureType texture) {
  // sgl_texture alone binds a view sokol_gl then ignores: texturing is a
  // separate flag, off by default. rlSetTexture does both jobs on
  // raylib, so this does too, and an empty texture turns it back off.
  if (texture.view_id == 0) {
    sgl_disable_texture();
    return;
  }
  sgl_enable_texture();
  sgl_texture({texture.view_id}, {texture.sampler_id});
}
inline void backend_flush_draw_batch() {
  if (!backend_in_begin())
    return;
  const DrawMode mode = state().active_mode;
  sgl_end();
  backend_begin_draw(mode);
}
inline bool backend_check_draw_batch_limit(int vertices) {
  // sokol-gl vertex buffer holds 262144 vertices (sgl_desc in backend).
  if (state().batch_vertices + vertices <= 262144)
    return false;
  backend_flush_draw_batch();
  state().batch_vertices = 0;
  return true;
}
inline void backend_set_depth_test(bool enabled) {
  gl_state().depth_test = enabled;
  apply_state_pipeline();
}
inline void backend_set_depth_mask(bool enabled) {
  gl_state().depth_write = enabled;
  apply_state_pipeline();
}
inline void backend_set_culling(bool enabled) {
  gl_state().culling = enabled;
  apply_state_pipeline();
}
inline void backend_enable_texture(TextureType texture) {
  sgl_enable_texture();
  backend_set_draw_texture(texture);
}
inline void backend_disable_texture() { sgl_disable_texture(); }
inline void backend_active_texture_slot(int slot) {
  if (slot != 0)
    log_error("active_texture_slot: sokol-gl has one texture slot");
}
inline void backend_enable_texture_cubemap(TextureType) {
  log_error("enable_texture_cubemap: unsupported on sokol-gl");
}
inline void backend_disable_texture_cubemap() {}
inline void backend_enable_shader(graphics::ShaderType) {
  log_error("enable_shader: custom shaders unsupported on sokol-gl "
            "(precompiled pipelines only)");
}
inline void backend_disable_shader() {}


struct VaoAttrib {
  std::uint32_t buffer = 0;
  int components = 0;
  int type = 0;
  bool normalized = false;
  int stride = 0;
  int offset = 0;
  int divisor = 0;
  bool enabled = false;
};
struct VaoState {
  std::uint32_t vertex_buffer = 0;
  std::uint32_t element_buffer = 0;
  VaoAttrib attribs[8]{};
};
struct VboState {
  std::vector<std::uint8_t> cpu;
  sg_buffer gpu{};
  bool dynamic = false;
  bool element = false;
};
struct FbState {
  TextureType color{};
  TextureType depth{};
  graphics::RenderTextureType rt{};
  bool rt_built = false;
};
inline std::unordered_map<std::uint32_t, VboState> &vbos() {
  static std::unordered_map<std::uint32_t, VboState> m;
  return m;
}
inline std::unordered_map<std::uint32_t, VaoState> &vaos() {
  static std::unordered_map<std::uint32_t, VaoState> m;
  return m;
}
inline std::unordered_map<std::uint32_t, FbState> &fbs() {
  static std::unordered_map<std::uint32_t, FbState> m;
  return m;
}
inline std::uint32_t &vao_next_id() {
  static std::uint32_t id = 1;
  return id;
}
inline std::uint32_t &active_vao() {
  static std::uint32_t id = 0;
  return id;
}
inline std::uint32_t &active_fb() {
  static std::uint32_t id = 0;
  return id;
}

inline std::uint32_t backend_load_vertex_buffer(
    std::span<const std::uint8_t> bytes, bool dynamic) {
  const std::uint32_t id = vao_next_id()++;
  VboState st;
  st.cpu.assign(bytes.begin(), bytes.end());
  st.dynamic = dynamic;
  sg_buffer_desc desc{};
  desc.size = bytes.size();
  desc.usage.vertex_buffer = true;
  desc.usage.stream_update = dynamic;
  desc.data = dynamic ? sg_range{} : sg_range{bytes.data(), bytes.size()};
  desc.label = "vao-vbo";
  st.gpu = sg_make_buffer(&desc);
  if (dynamic && sg_query_buffer_state(st.gpu) == SG_RESOURCESTATE_VALID)
    sg_update_buffer(st.gpu, sg_range{bytes.data(), bytes.size()});
  vbos()[id] = std::move(st);
  return id;
}
inline std::uint32_t backend_load_vertex_buffer_element(
    std::span<const std::uint8_t> bytes, bool dynamic) {
  const std::uint32_t id = backend_load_vertex_buffer(bytes, dynamic);
  vbos()[id].element = true;
  return id;
}
inline void backend_update_vertex_buffer(std::uint32_t id,
                                         std::span<const std::uint8_t> bytes,
                                         std::size_t offset) {
  auto it = vbos().find(id);
  if (it == vbos().end())
    return;
  auto &st = it->second;
  if (offset + bytes.size() > st.cpu.size())
    st.cpu.resize(offset + bytes.size());
  std::copy(bytes.begin(), bytes.end(),
            st.cpu.begin() + static_cast<std::ptrdiff_t>(offset));
  if (st.dynamic && sg_query_buffer_state(st.gpu) == SG_RESOURCESTATE_VALID)
    sg_update_buffer(st.gpu, sg_range{st.cpu.data(), st.cpu.size()});
}
inline void backend_unload_vertex_buffer(std::uint32_t id) {
  auto it = vbos().find(id);
  if (it == vbos().end())
    return;
  // Post-shutdown: drop the CPU record without touching the dead GPU.
  if (!sg_isvalid()) {
    vbos().erase(it);
    return;
  }
  if (it->second.gpu.id)
    sg_destroy_buffer(it->second.gpu);
  vbos().erase(it);
}
inline std::uint32_t backend_load_vertex_array() {
  const std::uint32_t id = vao_next_id()++;
  vaos()[id] = VaoState{};
  return id;
}
inline void backend_unload_vertex_array(std::uint32_t id) { vaos().erase(id); }
inline void backend_enable_vertex_array(std::uint32_t id) { active_vao() = id; }
inline void backend_disable_vertex_array() { active_vao() = 0; }
inline void backend_enable_vertex_buffer(std::uint32_t id) {
  auto it = vaos().find(active_vao());
  if (it != vaos().end())
    it->second.vertex_buffer = id;
}
inline void backend_disable_vertex_buffer() {
  auto it = vaos().find(active_vao());
  if (it != vaos().end())
    it->second.vertex_buffer = 0;
}
inline void backend_enable_vertex_buffer_element(std::uint32_t id) {
  auto it = vaos().find(active_vao());
  if (it != vaos().end())
    it->second.element_buffer = id;
}
inline void backend_disable_vertex_buffer_element() {
  auto it = vaos().find(active_vao());
  if (it != vaos().end())
    it->second.element_buffer = 0;
}
inline void backend_set_vertex_attribute(int index, int components, int type,
                                         bool normalized, int stride,
                                         int offset) {
  auto it = vaos().find(active_vao());
  if (it == vaos().end() || index < 0 || index >= 8)
    return;
  VaoAttrib &a = it->second.attribs[index];
  a.buffer = it->second.vertex_buffer;
  a.components = components;
  a.type = type;
  a.normalized = normalized;
  a.stride = stride;
  a.offset = offset;
  a.enabled = true;
}
inline void backend_set_vertex_attribute_divisor(int index, int divisor) {
  auto it = vaos().find(active_vao());
  if (it != vaos().end() && index >= 0 && index < 8)
    it->second.attribs[index].divisor = divisor;
}

inline float read_attrib(const VboState &buf, const VaoAttrib &a, int vertex,
                         int component) {
  const int stride = a.stride > 0 ? a.stride : a.components * 4;
  const size_t base = static_cast<size_t>(a.offset) +
                      static_cast<size_t>(vertex) * stride;
  if (a.type == 1) { // unsigned byte
    const size_t off = base + static_cast<size_t>(component);
    if (off >= buf.cpu.size())
      return 0.f;
    return a.normalized ? buf.cpu[off] / 255.f
                        : static_cast<float>(buf.cpu[off]);
  }
  const size_t off = base + static_cast<size_t>(component) * 4;
  if (off + 4 > buf.cpu.size())
    return 0.f;
  if (a.type == 2) {
    std::int32_t v;
    std::memcpy(&v, buf.cpu.data() + off, 4);
    return a.normalized ? v / 2147483647.f : static_cast<float>(v);
  }
  if (a.type == 3) {
    std::uint32_t v;
    std::memcpy(&v, buf.cpu.data() + off, 4);
    return a.normalized ? v / 4294967295.f : static_cast<float>(v);
  }
  float v;
  std::memcpy(&v, buf.cpu.data() + off, 4);
  return v;
}

inline void draw_vao_replay(int count, int instances, bool indexed) {
  capture::record("vao_draw", RectangleType{0, 0, 0, 0},
                  Color{255, 255, 255, 255}, "");
  auto it = vaos().find(active_vao());
  if (it == vaos().end())
    return;
  const VaoState &vao = it->second;
  const VaoAttrib &pos = vao.attribs[0];
  if (!pos.enabled)
    return;
  auto pos_it = vbos().find(pos.buffer);
  if (pos_it == vbos().end())
    return;
  // Default-shader replay: position (loc 0), texcoord (1), color (5),
  // other locs read as instance data only when loc 0..5 cover them via
  // divisor attributes feeding position offsets is out of scope; instanced
  // attributes beyond color are ignored on sokol (custom shaders only).
  sgl_begin_triangles();
  for (int inst = 0; inst < instances; inst++) {
    for (int i = 0; i < count; i++) {
      int vertex = i;
      if (indexed) {
        auto el = vbos().find(vao.element_buffer);
        if (el == vbos().end())
          break;
        const auto &cpu = el->second.cpu;
        if (cpu.size() >= static_cast<size_t>(count) * 4) {
          std::uint32_t idx;
          std::memcpy(&idx, cpu.data() + static_cast<size_t>(i) * 4, 4);
          vertex = static_cast<int>(idx);
        } else if (cpu.size() >= static_cast<size_t>(count) * 2) {
          std::uint16_t idx;
          std::memcpy(&idx, cpu.data() + static_cast<size_t>(i) * 2, 2);
          vertex = idx;
        } else {
          break;
        }
      }
      const auto fetch = [&](int loc, int comp) -> float {
        if (loc < 0 || loc >= 8)
          return comp == 3 ? 1.f : 0.f;
        const VaoAttrib &a = vao.attribs[loc];
        if (!a.enabled || comp >= a.components)
          return comp == 3 ? 1.f : 0.f;
        auto bit = vbos().find(a.buffer);
        if (bit == vbos().end())
          return 0.f;
        const int vtx = a.divisor > 0 ? inst / a.divisor : vertex;
        return read_attrib(bit->second, a, vtx, comp);
      };
      const float x = fetch(0, 0), y = fetch(0, 1), z = fetch(0, 2);
      const float u = fetch(1, 0), v = fetch(1, 1);
      // Absent color attribute reads as white (GL default attrib value
      // is white for color in the sgl default shader path).
      const bool has_color = vao.attribs[2].enabled;
      const float r = has_color ? fetch(2, 0) : 1.f;
      const float g = has_color ? fetch(2, 1) : 1.f;
      const float b = has_color ? fetch(2, 2) : 1.f;
      const float al = has_color ? fetch(2, 3) : 1.f;
      sgl_v3f_t2f_c4f(x, y, z, u, v, r, g, b, al);
    }
  }
  sgl_end();
}

inline void backend_enable_vertex_attribute(int index) {
  auto it = vaos().find(active_vao());
  if (it != vaos().end() && index >= 0 && index < 8)
    it->second.attribs[index].enabled = true;
}
inline void backend_disable_vertex_attribute(int index) {
  auto it = vaos().find(active_vao());
  if (it != vaos().end() && index >= 0 && index < 8)
    it->second.attribs[index].enabled = false;
}
inline void backend_draw_vertex_array_instanced(int count, int instances) {
  draw_vao_replay(count, instances, false);
}
inline void backend_draw_vertex_array_elements_instanced(int count,
                                                         int instances) {
  draw_vao_replay(count, instances, true);
}
inline void backend_set_uniform(int loc, const void *, int type, int) {
  if (loc == 6) // matrix_mvp handled via sgl matrices by callers
    return;
  if (type == 8)
    return; // samplers bind through set_draw_texture
  log_error("set_uniform: custom shader uniforms unsupported on sokol-gl");
}
inline void backend_set_uniform_matrix(int loc, MatrixType m) {
  if (loc == 6) { // matrix_mvp
    sgl_matrix_mode_projection();
    sgl_load_matrix(matrix_to_float_v(m).data());
    sgl_matrix_mode_modelview();
    return;
  }
  log_error("set_uniform_matrix: custom shader uniforms unsupported on sokol-gl");
}
inline std::uint32_t backend_load_framebuffer() {
  const std::uint32_t id = vao_next_id()++;
  fbs()[id] = FbState{};
  return id;
}
inline void backend_unload_framebuffer(std::uint32_t id) {
  auto it = fbs().find(id);
  if (it != fbs().end() && it->second.rt_built) {
    graphics::RenderTextureType rt = it->second.rt;
    unload_render_texture(rt);
  }
  fbs().erase(id);
}
inline void backend_framebuffer_attach(std::uint32_t fb, TextureType texture,
                                       int attach_type, int) {
  auto it = fbs().find(fb);
  if (it == fbs().end())
    return;
  if (attach_type == 0)
    it->second.color = texture;
  else
    it->second.depth = texture;
  it->second.rt_built = false;
}
inline bool backend_framebuffer_complete(std::uint32_t fb) {
  auto it = fbs().find(fb);
  return it != fbs().end() && it->second.color.img_id != 0;
}
inline void backend_enable_framebuffer(std::uint32_t fb) {
  auto it = fbs().find(fb);
  if (it == fbs().end() || it->second.color.img_id == 0)
    return;
  FbState &st = it->second;
  if (!st.rt_built) {
    st.rt = graphics::RenderTextureType{};
    st.rt.color_img_id = st.color.img_id;
    st.rt.width = static_cast<int>(st.color.width);
    st.rt.height = static_cast<int>(st.color.height);
    sg_view_desc vd{};
    vd.color_attachment.image = sg_image{st.color.img_id};
    vd.label = "fb-color-view";
    st.rt.color_view_id = sg_make_view(&vd).id;
    vd = sg_view_desc{};
    vd.texture.image = sg_image{st.color.img_id};
    vd.label = "fb-tex-view";
    st.rt.tex_view_id = sg_make_view(&vd).id;
    st.rt.sampler_id = st.color.sampler_id;
    if (st.depth.img_id) {
      st.rt.depth_img_id = st.depth.img_id;
      sg_view_desc dd{};
      dd.depth_stencil_attachment.image = sg_image{st.depth.img_id};
      dd.label = "fb-depth-view";
      st.rt.depth_view_id = sg_make_view(&dd).id;
    }
    st.rt_built = true;
  }
  active_fb() = fb;
  begin_texture_mode(st.rt);
}
inline void backend_disable_framebuffer() {
  if (active_fb() != 0)
    end_texture_mode();
  active_fb() = 0;
}
inline std::uint32_t backend_get_active_framebuffer() { return active_fb(); }
inline int backend_get_framebuffer_width() {
  auto it = fbs().find(active_fb());
  return it == fbs().end() ? 0 : static_cast<int>(it->second.color.width);
}
inline int backend_get_framebuffer_height() {
  auto it = fbs().find(active_fb());
  return it == fbs().end() ? 0 : static_cast<int>(it->second.color.height);
}
inline TextureType backend_load_texture_depth(int w, int h, bool) {
  sg_image_desc id{};
  id.usage.depth_stencil_attachment = true;
  id.width = w;
  id.height = h;
  id.pixel_format = SG_PIXELFORMAT_DEPTH_STENCIL;
  id.label = "fb-depth";
  sg_image img = sg_make_image(&id);
  TextureType tex{};
  tex.width = static_cast<float>(w);
  tex.height = static_cast<float>(h);
  tex.img_id = img.id;
  return tex;
}
inline std::uint32_t backend_load_render_batch(int, int) { return 1; }
inline void backend_unload_render_batch(std::uint32_t) {}
inline void backend_set_render_batch_active(std::uint32_t) {}
inline std::uint32_t backend_get_texture_id_default() {
  static TextureType white = [] {
    const std::uint8_t px[4] = {255, 255, 255, 255};
    return load_texture_from_rgba(px, 1, 1, 0);
  }();
  return white.img_id;
}
inline std::uint32_t backend_get_shader_id_default() { return 0; }

inline ShaderLocs backend_get_shader_locs_default() {
  // sgl vertex layout: position 0, texcoord 1, color 2; MVP is the
  // sgl matrix stack (loc 6 by convention for set_uniform_matrix).
  ShaderLocs out;
  out.vertex_position = 0;
  out.vertex_texcoord01 = 1;
  out.vertex_color = 2;
  out.matrix_mvp = 6;
  return out;
}
} // namespace detail_lowlevel

} // namespace afterhours
