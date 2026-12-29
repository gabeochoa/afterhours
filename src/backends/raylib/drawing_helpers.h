
#pragma once

// Declared rather than included for the same reason headless.h declares
// glFinish: the GL headers differ per platform, this signature doesn't.
extern "C" void glClear(unsigned int mask);

#include "../../arc_segments.h"
#include "../../blend.h"
#include "../../draw_transform.h"
#include "../../rounded_rect.h"
#include "../../texture_sampling.h"

#include <bitset>
#include <algorithm>
#include <cmath>
#include <vector>

namespace raylib {
// raylib.h first: it defines RL_*_TYPE, which keeps rlgl.h's own
// Matrix/Vector/Color typedefs from redefining them.
#include <raylib.h>
#include <rlgl.h>
} // namespace raylib
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <filesystem>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../../capture.h"
#include "../../low_level_state.h"
#include "../../render_capture.h"
#include "../../developer.h"
#include "../../graphics.h"
#include "texture_mode.h"
#include "../../render_counters.h"
#include "../../plugins/color.h"
#include "../../plugins/texture_manager.h"
#include "font_helper.h"

namespace afterhours::raylib_transform_detail {
// How many modelview pushes the library has up. rlgl won't say, and a 3D
// pass or a new target has to suspend exactly those transforms and put
// the stack back, not guess at one matrix.
inline int &depth() {
  static int value = 0;
  return value;
}
inline void push() {
  raylib::rlMatrixMode(RL_MODELVIEW);
  raylib::rlPushMatrix();
  ++depth();
}
inline void pop() {
  // No matrix mode call: rlgl's current matrix is the transform while a
  // push is up, and naming the modelview would pop the stack into that.
  raylib::rlPopMatrix();
  if (depth() > 0)
    --depth();
}
inline std::vector<MatrixType> suspend() {
  std::vector<MatrixType> saved;
  while (depth() > 0) {
    saved.push_back(raylib::rlGetMatrixTransform());
    pop();
  }
  return saved;
}
inline void restore(std::vector<MatrixType> saved) {
  for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
    push();
    detail_lowlevel::backend_load_matrix(*it);
  }
}
} // namespace afterhours::raylib_transform_detail

namespace afterhours::raylib_batch_detail {
inline bool install_flush() {
  batch_flush_hook() = [] { raylib::rlDrawRenderBatchActive(); };
  modelview_get_hook() = [] { return raylib::rlGetMatrixModelview(); };
  modelview_set_hook() = [](MatrixType m) {
    raylib::rlMatrixMode(RL_MODELVIEW);
    detail_lowlevel::backend_load_matrix(m);
  };
  modelview_compose_hook() = [](MatrixType outer, MatrixType inner) {
    return matrix_multiply(inner, outer);
  };
  transform_suspend_hook() = [] { return raylib_transform_detail::suspend(); };
  transform_restore_hook() = [](std::vector<MatrixType> saved) {
    raylib_transform_detail::restore(std::move(saved));
  };
  return true;
}
inline bool flush_installed = install_flush();
} // namespace afterhours::raylib_batch_detail

namespace raylib {
#define SMOOTH_CIRCLE_ERROR_RATE 0.5f
static Texture2D texShapes = {1, 1, 1, 1, 7};

// AI
inline int CalculateSegments(const float radius) {
  const float th =
      acosf(2 * powf(1 - SMOOTH_CIRCLE_ERROR_RATE / radius, 2) - 1);
  return (int)(ceilf(2 * PI / th) / 4.0f);
}

inline void DrawCorner(const float x, const float y, const float radius,
                       const int segments, const Color color, float angle) {
  const float stepLength = 90.0f / (float)segments;

  rlBegin(RL_TRIANGLES);
  rlColor4ub(color.r, color.g, color.b, color.a);

  for (int i = 0; i < segments; i++) {
    rlVertex2f(x, y);
    rlVertex2f(x + cosf(DEG2RAD * (angle + stepLength)) * radius,
               y + sinf(DEG2RAD * (angle + stepLength)) * radius);
    rlVertex2f(x + cosf(DEG2RAD * angle) * radius,
               y + sinf(DEG2RAD * angle) * radius);
    angle += stepLength;
  }
  rlEnd();
}

inline void DrawRectangleCustom(const Rectangle rec,
                                const float roundnessBottomRight,
                                const float roundnessBottomLeft,
                                const float roundnessTopRight,
                                const float roundnessTopLeft,
                                const int segments, const Color color) {
  // Calculate corner radius for each corner
  const float radiusBottomRight = (rec.width > rec.height)
                                      ? (rec.height * roundnessBottomRight) / 2
                                      : (rec.width * roundnessBottomRight) / 2;
  const float radiusBottomLeft = (rec.width > rec.height)
                                     ? (rec.height * roundnessBottomLeft) / 2
                                     : (rec.width * roundnessBottomLeft) / 2;
  const float radiusTopRight = (rec.width > rec.height)
                                   ? (rec.height * roundnessTopRight) / 2
                                   : (rec.width * roundnessTopRight) / 2;
  const float radiusTopLeft = (rec.width > rec.height)
                                  ? (rec.height * roundnessTopLeft) / 2
                                  : (rec.width * roundnessTopLeft) / 2;

  // Calculate number of segments to use for each corner
  const int segmentsBottomRight =
      (segments < 4) ? CalculateSegments(radiusBottomRight) : segments;
  const int segmentsBottomLeft =
      (segments < 4) ? CalculateSegments(radiusBottomLeft) : segments;
  const int segmentsTopRight =
      (segments < 4) ? CalculateSegments(radiusTopRight) : segments;
  const int segmentsTopLeft =
      (segments < 4) ? CalculateSegments(radiusTopLeft) : segments;

  // Draw the main rectangle (excluding corner areas)
  const float leftX = rec.x + radiusTopLeft;
  const float rightX =
      rec.x + rec.width -
      (radiusTopRight > 0 ? radiusTopRight : radiusBottomRight);
  const float topY = rec.y + radiusTopLeft;
  const float bottomY = rec.y + rec.height - radiusBottomLeft;

  // Center rectangle
  if (leftX < rightX && topY < bottomY) {
    DrawRectangleRec(Rectangle{leftX, topY, rightX - leftX, bottomY - topY},
                     color);
  }

  // Top rectangle (between top corners)
  if (radiusTopLeft > 0 || radiusTopRight > 0) {
    const float topRectLeft = rec.x + radiusTopLeft;
    const float topRectRight = rec.x + rec.width - radiusTopRight;
    if (topRectLeft < topRectRight) {
      DrawRectangleRec(Rectangle{topRectLeft, rec.y, topRectRight - topRectLeft,
                                 radiusTopLeft},
                       color);
    }
  }

  // Bottom rectangle (between bottom corners)
  if (radiusBottomLeft > 0 || radiusBottomRight > 0) {
    const float bottomRectLeft = rec.x + radiusBottomLeft;
    const float bottomRectRight = rec.x + rec.width - radiusBottomRight;
    if (bottomRectLeft < bottomRectRight) {
      DrawRectangleRec(
          Rectangle{bottomRectLeft, rec.y + rec.height - radiusBottomLeft,
                    bottomRectRight - bottomRectLeft, radiusBottomLeft},
          color);
    }
  }

  // Left rectangle (between left corners)
  if (radiusTopLeft > 0 || radiusBottomLeft > 0) {
    const float leftRectTop = rec.y + radiusTopLeft;
    const float leftRectBottom = rec.y + rec.height - radiusBottomLeft;
    if (leftRectTop < leftRectBottom) {
      DrawRectangleRec(Rectangle{rec.x, leftRectTop, radiusTopLeft,
                                 leftRectBottom - leftRectTop},
                       color);
    }
  }

  // Right rectangle (between right corners)
  if (radiusBottomRight > 0) {
    const float rightRectTop = rec.y + radiusTopRight;
    const float rightRectBottom = rec.y + rec.height - radiusBottomRight;
    DrawRectangleRec(Rectangle{rec.x + rec.width - radiusBottomRight,
                               rightRectTop, radiusBottomRight,
                               rightRectBottom - rightRectTop},
                     color);
  }

  if (radiusTopRight > 0) {
    const float rightRectTop = rec.y + radiusTopRight;
    const float rightRectBottom = rec.y + rec.height - radiusBottomRight;
    DrawRectangleRec(Rectangle{rec.x + rec.width - radiusTopRight, rightRectTop,
                               radiusTopRight, rightRectBottom - rightRectTop},
                     color);
  }

  // Draw each corner (only if radius > 0)
  if (radiusBottomRight > 0) {
    DrawCorner(rec.x + rec.width - radiusBottomRight,
               rec.y + rec.height - radiusBottomRight, radiusBottomRight,
               segmentsBottomRight, color, 0.0f);
  }
  if (radiusBottomLeft > 0) {
    DrawCorner(rec.x + radiusBottomLeft, rec.y + rec.height - radiusBottomLeft,
               radiusBottomLeft, segmentsBottomLeft, color, 90.0f);
  }
  if (radiusTopRight > 0) {
    DrawCorner(rec.x + rec.width - radiusTopRight, rec.y + radiusTopRight,
               radiusTopRight, segmentsTopRight, color, 270.0f);
  }
  if (radiusTopLeft > 0) {
    DrawCorner(rec.x + radiusTopLeft, rec.y + radiusTopLeft, radiusTopLeft,
               segmentsTopLeft, color, 180.0f);
  }
}

} // namespace raylib

namespace afterhours {

// Draw text with optional rotation support
// When rotation is non-zero, uses DrawTextPro to rotate around (centerX,
// centerY) When rotation is zero, uses standard DrawTextEx
inline void draw_text_ex(const raylib::Font requested, const char *content,
                         const Vector2Type position, const float font_size,
                         const float spacing, const Color color,
                         const float rotation = 0.0f,
                         const float centerX = 0.0f,
                         const float centerY = 0.0f) {
  // Hoisted: a view from a `const char *` still costs a strlen.
  if (capture::enabled())
    capture::record("text", {position.x, position.y, 0.f, font_size}, color,
                    content);
  // A not-yet-loaded or atlas-less font (raw LoadFontEx headless, an intro
  // scene before preload) draws in the default face. Only when there is no
  // usable default either does text draw nothing; raylib's own zero-font
  // substitution, the one that segfaults under a dynamic raylib, is never
  // reached.
  const raylib::Font font = usable_font_or_default(requested);
  if (!font.glyphs || !font.recs || font.glyphCount <= 0 ||
      font.texture.id == 0)
    return;
  warn_on_missing_glyphs(font, content);
  std::string shown;
  content = drawable_text(font, content, shown);
  if (std::abs(rotation) < 0.001f) {
    const std::vector<FaceRun> runs = fallback_runs(font, content);
    if (runs.empty())
      draw_text_marked(font, content, position, font_size, spacing, color);
    float x = position.x;
    for (const FaceRun &run : runs) {
      if (!run.face.glyphs || !run.face.recs || run.face.glyphCount <= 0 ||
          run.face.texture.id == 0) {
        x += estimate_text_size(run.text.c_str(), font_size).x + spacing;
        continue;
      }
      draw_text_marked(run.face, run.text.c_str(), {x, position.y},
                       font_size, spacing, color);
      x += measure_text_marked(run.face, run.text.c_str(), font_size,
                                 spacing).x +
           spacing;
    }
    return;
  }
  // Use DrawTextPro for rotated text
  // Origin is the offset from position to the rotation center
  raylib::Vector2 origin = {centerX - position.x, centerY - position.y};
  raylib::Vector2 drawPos = {centerX, centerY};
  raylib::DrawTextPro(font, content, drawPos, origin, rotation, font_size,
                      spacing, color);
}

inline void draw_text(const char *content, const float x, const float y,
                      const float font_size, const Color color) {
  if (!content) return;
  draw_text_ex(get_default_font(), content, {x, y}, font_size, 1.f, color);
}

inline void draw_rectangle_outline(const RectangleType rect,
                                   const Color color) {
  capture::record("rectangle_outline", rect, color);
  raylib::DrawRectangleLinesEx(rect, 3.f, color);
}

inline void draw_rectangle_outline(const RectangleType rect, const Color color,
                                   const float thickness) {
  capture::record("rectangle_outline", rect, color);
  raylib::DrawRectangleLinesEx(rect, thickness, color);
}

inline void draw_rectangle(const RectangleType rect, const Color color) {
  capture::record("rectangle", rect, color);
  raylib::DrawRectangleRec(rect, color);
}

inline void draw_rectangle_rounded(
    const RectangleType rect, const float roundness, const int segments,
    const Color color,
    const std::bitset<4> corners = std::bitset<4>().set()) {
  capture::record("rectangle_rounded", rect, color);
  if (corners.all()) {
    raylib::DrawRectangleRounded(rect, roundness, segments, color);
    return;
  }

  if (corners.none()) {
    draw_rectangle(rect, color);
    return;
  }

  const float ROUND = roundness;
  const float SHARP = 0.f;
  // DrawRectangleCustom takes its roundness args bottom-right first.
  raylib::DrawRectangleCustom(rect,
                              corners.test(0) ? ROUND : SHARP, // Bottom Right
                              corners.test(1) ? ROUND : SHARP, // Bottom Left
                              corners.test(2) ? ROUND : SHARP, // Top Right
                              corners.test(3) ? ROUND : SHARP, // Top-Left
                              segments, color);
}

inline void draw_rectangle_rounded_lines(
    const RectangleType rect, const float roundness, const int segments,
    const Color color,
    const std::bitset<4> corners = std::bitset<4>().set()) {
  capture::record("rectangle_rounded_lines", rect, color);
  if (corners.all()) {
    raylib::DrawRectangleRoundedLines(rect, roundness, segments, color);
    return;
  }

  if (corners.none()) {
    draw_rectangle_outline(rect, color);
    return;
  }

  // Partial mask: DrawRectangleRoundedLines rounds every corner, so walk
  // the perimeter with a per-corner radius (0 = sharp), like the sokol path.
  const float x = rect.x, y = rect.y, w = rect.width, h = rect.height;
  const float r = (w < h ? w : h) * 0.5f * roundness;
  const float rTL = corners.test(3) ? r : 0.f;
  const float rTR = corners.test(2) ? r : 0.f;
  const float rBL = corners.test(1) ? r : 0.f;
  const float rBR = corners.test(0) ? r : 0.f;
  const int segs = segments > 0 ? segments : 8;
  const float PI_HALF = PI * 0.5f;

  Vector2Type prev{x + rTL, y};
  bool has_prev = true;
  auto line_to = [&](Vector2Type p) {
    if (has_prev && (p.x != prev.x || p.y != prev.y))
      raylib::DrawLineEx(prev, p, 1.f, color);
    prev = p;
    has_prev = true;
  };
  auto arc_to = [&](float cx, float cy, float radius, float start) {
    for (int i = 0; i <= segs; i++) {
      const float a = start + PI_HALF * static_cast<float>(i) / segs;
      line_to(Vector2Type{cx + radius * cosf(a), cy + radius * sinf(a)});
    }
  };

  line_to(Vector2Type{x + w - rTR, y});
  arc_to(x + w - rTR, y + rTR, rTR, -PI_HALF);
  line_to(Vector2Type{x + w, y + h - rBR});
  arc_to(x + w - rBR, y + h - rBR, rBR, 0.f);
  line_to(Vector2Type{x + rBL, y + h});
  arc_to(x + rBL, y + h - rBL, rBL, PI_HALF);
  line_to(Vector2Type{x, y + rTL});
  arc_to(x + rTL, y + rTL, rTL, PI);
  line_to(Vector2Type{x + rTL, y});
}

inline void draw_rectangle_rounded_lines_ex(const RectangleType rect,
                                            const float roundness,
                                            const int segments,
                                            const float thickness,
                                            const Color color) {
  raylib::DrawRectangleRoundedLinesEx(rect, roundness, segments, thickness,
                                      color);
}

inline void draw_rectangle_gradient_v(const RectangleType rect, const Color top,
                                      const Color bottom) {
  capture::record_gradient(false, rect, top, bottom);
  raylib::DrawRectangleGradientV(static_cast<int>(rect.x),
                                 static_cast<int>(rect.y),
                                 static_cast<int>(rect.width),
                                 static_cast<int>(rect.height), top, bottom);
}

inline void draw_rectangle_gradient_h(const RectangleType rect,
                                      const Color left, const Color right) {
  capture::record_gradient(true, rect, left, right);
  raylib::DrawRectangleGradientH(static_cast<int>(rect.x),
                                 static_cast<int>(rect.y),
                                 static_cast<int>(rect.width),
                                 static_cast<int>(rect.height), left, right);
}

inline void draw_rectangle_gradient_ex(const RectangleType rect, const Color tl,
                                       const Color bl, const Color tr,
                                       const Color br) {
  raylib::DrawRectangleGradientEx(rect, tl, bl, tr, br);
}

// Raylib takes no count here and its gradient fan is fixed, so a big gradient
// disc keeps raylib's rim while the filled disc under it gets the shared one.
// Sokol moves both together. Closing this means emitting the fan ourselves,
// which is more than #78 asked for.
inline void draw_circle_gradient(int centerX, int centerY, float radius,
                                 Color inner, Color outer) {
#if RAYLIB_VERSION_MAJOR >= 6
  raylib::DrawCircleGradient(
      raylib::Vector2{static_cast<float>(centerX), static_cast<float>(centerY)},
      radius, inner, outer);
#else
  raylib::DrawCircleGradient(centerX, centerY, radius, inner, outer);
#endif
}

// Draw a rotated rounded rectangle
// rotation: angle in degrees (clockwise)
// The rectangle rotates around its center
inline void draw_rectangle_rounded_rotated(
    const RectangleType rect, const float roundness, const int segments,
    const Color color,
    const std::bitset<4> corners = std::bitset<4>().set(),
    const float rotation = 0.f) {
  // Skip rotation if angle is effectively zero
  if (std::abs(rotation) < 0.001f) {
    draw_rectangle_rounded(rect, roundness, segments, color, corners);
    return;
  }

  // Calculate center of the rectangle
  float centerX = rect.x + rect.width / 2.0f;
  float centerY = rect.y + rect.height / 2.0f;

  // Create a rect centered at origin
  RectangleType centeredRect = {-rect.width / 2.0f, -rect.height / 2.0f,
                                rect.width, rect.height};

  // Apply transformation: translate to center, rotate, then draw
  raylib_transform_detail::push();
  raylib::rlTranslatef(centerX, centerY, 0.0f);
  raylib::rlRotatef(rotation, 0.0f, 0.0f, 1.0f);

  // Draw the rectangle at origin (now rotated)
  draw_rectangle_rounded(centeredRect, roundness, segments, color, corners);

  raylib_transform_detail::pop();
}

// Draw a 9-slice (NPatch) texture stretched to fill a rectangle
inline void draw_texture_npatch(const raylib::Texture2D texture,
                                const RectangleType dest, int left, int top,
                                int right, int bottom,
                                const Color tint = Color{255, 255, 255, 255}) {
  raylib::NPatchInfo npatch_info = {
      .source = raylib::Rectangle{0.0f, 0.0f, static_cast<float>(texture.width),
                                  static_cast<float>(texture.height)},
      .left = left,
      .top = top,
      .right = right,
      .bottom = bottom,
      .layout = raylib::NPATCH_NINE_PATCH};
  raylib::DrawTextureNPatch(texture, npatch_info, dest,
                            raylib::Vector2{0.0f, 0.0f}, 0.0f, tint);
}

// Draw a ring segment (arc with thickness)
//
// Raylib reads segments < 4 as "you pick" and then picks badly: its heuristic
// halves its own answer, landing on 15 chords for a full ring at r=100 and
// 31 at r=400. Passing an explicit count is the way out, since raylib honours
// one. Sokol shares arc::segments_for_sweep, so the two backends put the rim
// in the same place. An explicit count still means exactly that count.
inline void draw_ring_segment(float centerX, float centerY, float innerRadius,
                              float outerRadius, float startAngle,
                              float endAngle, int segments, Color color) {
  if (segments < 4)
    segments = arc::segments_for_sweep(std::max(innerRadius, outerRadius),
                                       endAngle - startAngle);
  raylib::DrawRing(raylib::Vector2{centerX, centerY}, innerRadius, outerRadius,
                   startAngle, endAngle, segments, color);
}

// Draw a full ring (circle with hole)
inline void draw_ring(float centerX, float centerY, float innerRadius,
                      float outerRadius, int segments, Color color) {
  draw_ring_segment(centerX, centerY, innerRadius, outerRadius, 0.0f, 360.0f,
                    segments, color);
}

// Draw a ring outline (inner + outer arcs with end caps)
inline void draw_ring_lines(float centerX, float centerY, float innerRadius,
                            float outerRadius, float startAngle,
                            float endAngle, int segments, Color color) {
  capture::record("ring_lines",
                  RectangleType{centerX - outerRadius, centerY - outerRadius,
                                2 * outerRadius, 2 * outerRadius},
                  color, "");
  if (segments < 4)
    segments = arc::segments_for_sweep(std::max(innerRadius, outerRadius),
                                       endAngle - startAngle);
  raylib::DrawRingLines(raylib::Vector2{centerX, centerY}, innerRadius,
                        outerRadius, startAngle, endAngle, segments, color);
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
  float min_x = 1e30f, min_y = 1e30f, max_x = -1e30f, max_y = -1e30f;
  for (const auto &pt : local) {
    const float dx = pt.x - origin.x, dy = pt.y - origin.y;
    const float x = rect.x + origin.x + dx * c - dy * s;
    const float y = rect.y + origin.y + dx * s + dy * c;
    min_x = std::min(min_x, x);
    min_y = std::min(min_y, y);
    max_x = std::max(max_x, x);
    max_y = std::max(max_y, y);
  }
  capture::record("rectangle_pro",
                  RectangleType{min_x, min_y, max_x - min_x, max_y - min_y},
                  color, "");
  raylib::DrawRectanglePro(rect, origin, rotation, color);
}

// Draw text rotated about `origin` (relative to position).
inline void draw_text_pro(const raylib::Font font, const char *content,
                          const Vector2Type position,
                          const Vector2Type origin, const float rotation,
                          const float font_size, const float spacing,
                          const Color color) {
  capture::record("text", RectangleType{position.x, position.y, 0.f, font_size},
                  color, content ? content : "");
  raylib::DrawTextPro(font, content, position, origin, rotation, font_size,
                      spacing, color);
}

// Begin scissor mode (clipping rectangle). Scissor is device-pixel, so scale
// logical coords by the supersample factor to match the render texture.
// Skips the call when the mode is already active: rlSetBlendMode flushes the
// GPU batch whenever it differs.
inline int to_rl_factor(blend::Factor factor) {
  switch (factor) {
  case blend::Factor::Zero:
    return RL_ZERO;
  case blend::Factor::One:
    return RL_ONE;
  case blend::Factor::SrcColor:
    return RL_SRC_COLOR;
  case blend::Factor::OneMinusSrcColor:
    return RL_ONE_MINUS_SRC_COLOR;
  case blend::Factor::SrcAlpha:
    return RL_SRC_ALPHA;
  case blend::Factor::OneMinusSrcAlpha:
    return RL_ONE_MINUS_SRC_ALPHA;
  case blend::Factor::DstColor:
    return RL_DST_COLOR;
  case blend::Factor::OneMinusDstColor:
    return RL_ONE_MINUS_DST_COLOR;
  case blend::Factor::DstAlpha:
    return RL_DST_ALPHA;
  case blend::Factor::OneMinusDstAlpha:
    return RL_ONE_MINUS_DST_ALPHA;
  case blend::Factor::SrcAlphaSaturate:
    return RL_SRC_ALPHA_SATURATE;
  }
  return RL_ONE;
}

inline int to_rl_equation(blend::Equation equation) {
  switch (equation) {
  case blend::Equation::Add:
    return RL_FUNC_ADD;
  case blend::Equation::Subtract:
    return RL_FUNC_SUBTRACT;
  case blend::Equation::ReverseSubtract:
    return RL_FUNC_REVERSE_SUBTRACT;
  case blend::Equation::Min:
    return RL_MIN;
  case blend::Equation::Max:
    return RL_MAX;
  }
  return RL_FUNC_ADD;
}

inline void apply_blend_separate(const blend::Separate &separate) {
  raylib::rlSetBlendFactorsSeparate(
      to_rl_factor(separate.src_rgb), to_rl_factor(separate.dst_rgb),
      to_rl_factor(separate.src_alpha), to_rl_factor(separate.dst_alpha),
      to_rl_equation(separate.rgb_eq), to_rl_equation(separate.alpha_eq));
  raylib::rlSetBlendMode(raylib::RL_BLEND_CUSTOM_SEPARATE);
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
  if (mode == blend::detail::current_mode())
    return;
  blend::detail::current_mode() = mode;
  blend::detail::transition_count()++;
  switch (mode) {
  case blend::Mode::Alpha:
    raylib::rlSetBlendMode(raylib::RL_BLEND_ALPHA);
    break;
  case blend::Mode::Additive:
    raylib::rlSetBlendMode(raylib::RL_BLEND_ADDITIVE);
    break;
  case blend::Mode::Multiplied:
    raylib::rlSetBlendMode(raylib::RL_BLEND_MULTIPLIED);
    break;
  case blend::Mode::AlphaPremultiply:
    raylib::rlSetBlendMode(raylib::RL_BLEND_ALPHA_PREMULTIPLY);
    break;
  case blend::Mode::CustomSeparate:
    break;
  }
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

// Restores the previous mode, so a scope inside a matching one is free.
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

namespace raylib_shader_detail {
inline bool draw_quad(graphics::ShaderType &shader, RectangleType rect,
                      float uv_x, float uv_y, float uv_w, float uv_h,
                      Color tint, unsigned int texture_id) {
  if (!graphics::is_shader_valid(shader) || !(rect.width > 0.f) ||
      !(rect.height > 0.f))
    return false;
  capture::record("shader_rect", rect, tint);
  graphics::begin_shader_mode(shader);
  // The shapes texture when nothing is sampled, as draw_quad does: bare
  // vertices sample whatever the last draw bound.
  raylib::rlSetTexture(texture_id ? texture_id
                                  : raylib::GetShapesTexture().id);
  raylib::rlBegin(RL_QUADS);
  raylib::rlColor4ub(tint.r, tint.g, tint.b, tint.a);
  const float x[4] = {rect.x, rect.x + rect.width, rect.x + rect.width, rect.x};
  const float y[4] = {rect.y, rect.y, rect.y + rect.height, rect.y + rect.height};
  const float u[4] = {uv_x, uv_x + uv_w, uv_x + uv_w, uv_x};
  const float v[4] = {uv_y, uv_y, uv_y + uv_h, uv_y + uv_h};
  for (int i = 3; i >= 0; --i) {
    raylib::rlTexCoord2f(u[i], v[i]);
    raylib::rlVertex2f(x[i], y[i]);
  }
  raylib::rlEnd();
  raylib::rlSetTexture(0);
  graphics::end_shader_mode();
  return true;
}
} // namespace raylib_shader_detail

// The quad a user fragment program runs on (shader_source.h).
inline bool draw_shader_rect(graphics::ShaderType &shader, RectangleType rect,
                             Color tint) {
  return raylib_shader_detail::draw_quad(shader, rect, 0.f, 0.f, 1.f, 1.f,
                                         tint, 0);
}

inline bool draw_shader_texture(graphics::ShaderType &shader, TextureType tex,
                                RectangleType src, RectangleType dest,
                                Color tint) {
  if (!tex.id || tex.width <= 0 || tex.height <= 0)
    return false;
  return raylib_shader_detail::draw_quad(
      shader, dest, src.x / static_cast<float>(tex.width),
      src.y / static_cast<float>(tex.height),
      src.width / static_cast<float>(tex.width),
      src.height / static_cast<float>(tex.height), tint, tex.id);
}
// A texture mode can be left and returned to from anywhere here.
inline bool offscreen_detour_available() { return true; }
inline float current_target_scale();

inline void begin_scissor_mode(int x, int y, int width, int height) {
  draw_transform_detail::scissor() = std::array<int, 4>{x, y, width, height};
  const auto transform = draw_transform_detail::current();
  const float s = current_target_scale();
  if (!transform.active) {
    // A world camera, if one is up. Inside a detour the target's own
    // transform is the whole story, so the camera must not also apply.
    const auto t = graphics::detail::scissor_transform();
    const float x0 = (x * t.scale + t.translate_x) * s;
    const float y0 = (y * t.scale + t.translate_y) * s;
    const float x1 = ((x + width) * t.scale + t.translate_x) * s;
    const float y1 = ((y + height) * t.scale + t.translate_y) * s;
    raylib::BeginScissorMode(static_cast<int>(std::floor(std::min(x0, x1))),
                             static_cast<int>(std::floor(std::min(y0, y1))),
                             static_cast<int>(std::ceil(std::abs(x1 - x0))),
                             static_cast<int>(std::ceil(std::abs(y1 - y0))));
    return;
  }
  raylib::BeginScissorMode(
      static_cast<int>(std::floor((x + transform.x) * s)),
      static_cast<int>(std::floor((y + transform.y) * s)),
      static_cast<int>(std::ceil(width * s)),
      static_cast<int>(std::ceil(height * s)));
}

inline void push_draw_transform(float scale, float x, float y) {
  draw_transform_detail::stack().push_back({scale, x, y, true});
  // A camera, which sets the modelview outright. The texture stack saved
  // whatever surrounded this target and restores it on the way out.
  raylib::BeginMode2D(raylib::Camera2D{
      {x * scale, y * scale}, {0.f, 0.f}, 0.f, scale});
}
inline void pop_draw_transform() {
  if (!draw_transform_detail::stack().empty())
    draw_transform_detail::stack().pop_back();
  raylib::EndMode2D();
}
// The texture-mode stack saves and restores the exact modelview, so a
// detour doesn't have to reconstruct the camera or matrix around it.
inline void resume_draw_transform() {}
inline float current_target_scale() {
  const auto transform = draw_transform_detail::current();
  if (transform.active)
    return transform.scale;
  const auto &stack = texture_mode_stack();
  if (!stack.empty() && stack.back().rt) {
    const auto &frame = stack.back();
    // An ordinary render texture is drawn in its own pixels even while
    // the frame around it is supersampled; only a target that declared
    // a logical size has a scale.
    return frame.logical_width > 0
               ? static_cast<float>(frame.rt->texture.width) /
                     static_cast<float>(frame.logical_width)
               : 1.f;
  }
  return static_cast<float>(graphics::render_scale());
}

// End scissor mode (stop clipping)
inline void end_scissor_mode() {
  draw_transform_detail::scissor().reset();
  raylib::EndScissorMode();
}

// Push rotation transform
inline void push_rotation(float centerX, float centerY, float rotation) {
  raylib_transform_detail::push();
  if (std::abs(rotation) >= 0.001f) {
    raylib::rlTranslatef(centerX, centerY, 0.0f);
    raylib::rlRotatef(rotation, 0.0f, 0.0f, 1.0f);
    raylib::rlTranslatef(-centerX, -centerY, 0.0f);
  }
}

// Pop rotation transform
inline void pop_rotation() { raylib_transform_detail::pop(); }

namespace detail {
inline void push_world_transform(Vector2Type offset, Vector2Type target,
                                 float zoom) {
  raylib_transform_detail::push();
  raylib::rlTranslatef(offset.x, offset.y, 0.f);
  raylib::rlScalef(zoom, zoom, 1.f);
  raylib::rlTranslatef(-target.x, -target.y, 0.f);
}
inline void pop_world_transform() { raylib_transform_detail::pop(); }
} // namespace detail
// Push a whole 2D transform, with up to four clip masks in layout space.
//
// rlgl applies its matrix on the CPU while it batches. That's exact for
// anything affine and keeps a caller's own shader working underneath, so
// scale, rotation and skew go that way. It can't do perspective at all:
// the CPU path drops w instead of dividing by it, which I measured
// before writing this -- a card turned 60 degrees came out sheared at
// full width rather than foreshortened. Projective work and clip masks
// therefore run through a small shader, where the GPU divides and the
// fragment stage can feather an edge the scissor never could.
//
// The cost is honest: that shader replaces a caller's own for as long as
// it's up, and each push flushes the batch. Affine pushes inside it (a
// skewed label in a flipped card) still go to the CPU matrix, which
// composes correctly because the vertices are skewed before the shader
// projects them.
namespace detail_transform_shader {
struct Level {
  bool shader = false;
  Transform2D transform;
  std::vector<ClipMask> clips;
};
inline std::vector<Level> &levels() {
  static std::vector<Level> v;
  return v;
}
inline graphics::ShaderType *program() {
  static graphics::ShaderType shader = [] {
    const char *vs = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec4 vertexColor;
uniform mat4 mvp;
uniform mat4 uiTransform;
out vec2 fragTexCoord;
out vec4 fragColor;
out vec2 fragLocal;
void main() {
  fragTexCoord = vertexTexCoord;
  fragColor = vertexColor;
  // Interpolated with perspective correction, so this is the exact
  // layout position of the fragment and not an approximation of it.
  fragLocal = vertexPosition.xy;
  vec4 p = uiTransform * vec4(vertexPosition, 1.0);
  gl_Position = mvp * vec4(p.xy, 0.0, p.w);
})";
    const char *fs = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
in vec2 fragLocal;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform int uiClipCount;
uniform vec4 uiClip[4];
uniform float uiFeather[4];
out vec4 finalColor;
void main() {
  vec4 color = texture(texture0, fragTexCoord) * colDiffuse * fragColor;
  for (int i = 0; i < uiClipCount; i++) {
    vec2 lo = uiClip[i].xy;
    vec2 hi = lo + uiClip[i].zw;
    vec2 d = min(fragLocal - lo, hi - fragLocal);
    float inside = min(d.x, d.y);
    float feather = uiFeather[i];
    color.a *= feather > 0.0 ? clamp(inside / feather, 0.0, 1.0)
                             : step(0.0, inside);
  }
  if (color.a <= 0.0) discard;
  finalColor = color;
})";
    return graphics::load_shader_from_memory_named("afterhours.ui_transform",
                                                   vs, fs);
  }();
  return graphics::is_shader_valid(shader) ? &shader : nullptr;
}
inline void apply(const Level &level, bool begin = true) {
  graphics::ShaderType *shader = program();
  if (!shader)
    return;
  if (begin)
    graphics::begin_shader_mode(*shader);
  graphics::set_shader_value_matrix(
      *shader, graphics::get_shader_location(*shader, "uiTransform"),
      level.transform.to_matrix());
  const int count = static_cast<int>(std::min<size_t>(level.clips.size(), 4));
  graphics::set_shader_value(*shader,
                             graphics::get_shader_location(*shader, "uiClipCount"),
                             &count, graphics::SHADER_UNIFORM_INT);
  if (count > 0) {
    float rects[16]{};
    float feathers[4]{};
    for (int i = 0; i < count; ++i) {
      rects[i * 4] = level.clips[i].rect.x;
      rects[i * 4 + 1] = level.clips[i].rect.y;
      rects[i * 4 + 2] = level.clips[i].rect.width;
      rects[i * 4 + 3] = level.clips[i].rect.height;
      feathers[i] = level.clips[i].feather;
    }
    graphics::set_shader_value_v(
        *shader, graphics::get_shader_location(*shader, "uiClip"), rects,
        graphics::SHADER_UNIFORM_VEC4, count);
    graphics::set_shader_value_v(
        *shader, graphics::get_shader_location(*shader, "uiFeather"), feathers,
        graphics::SHADER_UNIFORM_FLOAT, count);
  }
}
} // namespace detail_transform_shader

inline bool clip_masks_supported() { return true; }

inline void push_transform(const Transform2D &t,
                           std::span<const ClipMask> clips = {}) {
  detail_transform::push(t);
  auto &levels = detail_transform_shader::levels();
  const bool shader =
      (!t.is_affine() || !clips.empty()) &&
      detail_transform_shader::program() != nullptr;
  levels.push_back({shader, t, {clips.begin(), clips.end()}});
  if (shader) {
    detail_transform_shader::apply(levels.back());
    return;
  }
  raylib_transform_detail::push();
  const MatrixType m = t.to_matrix();
  const float matf[16] = {m.m0, m.m1, m.m2,  m.m3,  m.m4,  m.m5,
                          m.m6, m.m7, m.m8,  m.m9,  m.m10, m.m11,
                          m.m12, m.m13, m.m14, m.m15};
  raylib::rlMultMatrixf(matf);
}
inline void pop_transform() {
  detail_transform::pop();
  auto &levels = detail_transform_shader::levels();
  if (levels.empty())
    return;
  const bool shader = levels.back().shader;
  levels.pop_back();
  if (!shader) {
    raylib_transform_detail::pop();
    return;
  }
  graphics::end_shader_mode();
  // The shader stack put the outer program back. When that program is
  // this transform shader, its uniforms still hold the inner level, so
  // restore those without beginning it a second time. An affine level
  // between shader levels doesn't change the program in force.
  const auto &shaders = graphics::shader_mode_stack();
  const auto *program = detail_transform_shader::program();
  if (program && !shaders.empty() && shaders.back().id == program->id)
    for (auto it = levels.rbegin(); it != levels.rend(); ++it)
      if (it->shader) {
        detail_transform_shader::apply(*it, false);
        break;
      }
}

// Line drawing primitives
inline void draw_line(int x1, int y1, int x2, int y2, Color color) {
  raylib::DrawLine(x1, y1, x2, y2, color);
}

inline void draw_line_ex(Vector2Type start, Vector2Type end, float thickness,
                         Color color) {
  capture::record("line", RectangleType{start.x, start.y, end.x - start.x, end.y - start.y}, color, "");
  raylib::DrawLineEx(start, end, thickness, color);
}

inline void draw_line_strip(Vector2Type *points, int point_count, Color color) {
  raylib::DrawLineStrip(points, point_count, color);
}

inline bool check_collision_point_line(Vector2Type point, Vector2Type p1,
                                       Vector2Type p2, float threshold) {
  return raylib::CheckCollisionPointLine(point, p1, p2, threshold);
}

inline bool check_collision_recs(RectangleType a, RectangleType b) {
  return raylib::CheckCollisionRecs(a, b);
}

inline RectangleType get_collision_rec(RectangleType a, RectangleType b) {
  return raylib::GetCollisionRec(a, b);
}

// Circle drawing primitives
//
// Raylib's own disc isn't radius-adaptive either, and it takes no count to
// argue with: checked in 5.5, DrawCircle and DrawCircleV both call
// DrawCircleSector(center, radius, 0, 360, 36, color), DrawCircleLinesV
// steps 10 degrees at a time for the same 36, and DrawCircleGradient and
// DrawEllipse are fixed too. So the filled disc goes through DrawCircleSector
// directly, which is the call DrawCircleV was making anyway, with the shared
// count in place of the 36. That drops small discs from 36 chords to sokol's
// 32 -- a quarter of a pixel of sagitta doesn't arrive until r=52, so nothing
// visible moves, and the backends finally agree. The outline has no such
// escape: DrawCircleSectorLines draws the two radii unconditionally, so a
// full turn through it would leave a line from the centre to the rim. Ours
// emits the chords itself, as line pairs, since rlBegin has no strip.
inline void draw_circle_v(Vector2Type center, float radius, Color color) {
  capture::record("circle", RectangleType{center.x - radius, center.y - radius, 2 * radius, 2 * radius}, color, "");
  raylib::DrawCircleSector(center, radius, 0.0f, 360.0f,
                           arc::segments_for_radius(radius), color);
}

inline void draw_circle(int centerX, int centerY, float radius, Color color) {
  raylib::DrawCircleSector(
      raylib::Vector2{static_cast<float>(centerX),
                      static_cast<float>(centerY)},
      radius, 0.0f, 360.0f, arc::segments_for_radius(radius), color);
}

namespace detail_arc {
inline void circle_lines(Vector2Type center, float radius, Color color) {
  const int segments = arc::segments_for_radius(radius);
  // Shapes texture bound explicitly: bare rlBegin vertices otherwise sample
  // whatever the last draw left bound.
  const raylib::Texture2D shapes = raylib::GetShapesTexture();
  const raylib::Rectangle rec = raylib::GetShapesTextureRectangle();
  const float u = (rec.x + rec.width * 0.5f) / static_cast<float>(shapes.width);
  const float v =
      (rec.y + rec.height * 0.5f) / static_cast<float>(shapes.height);
  raylib::rlSetTexture(shapes.id);
  raylib::rlBegin(RL_LINES);
  raylib::rlColor4ub(color.r, color.g, color.b, color.a);
  for (int i = 0; i < segments; i++) {
    for (const int j : {i, i + 1}) {
      const float a =
          static_cast<float>(j) * 2.0f * PI / static_cast<float>(segments);
      raylib::rlTexCoord2f(u, v);
      raylib::rlVertex2f(center.x + radius * std::cos(a),
                         center.y + radius * std::sin(a));
    }
  }
  raylib::rlEnd();
  raylib::rlSetTexture(0);
}
} // namespace detail_arc

inline void draw_circle_lines_v(Vector2Type center, float radius,
                                Color color) {
  capture::record("circle_lines",
                  RectangleType{center.x - radius, center.y - radius,
                                2 * radius, 2 * radius},
                  color, "");
  detail_arc::circle_lines(center, radius, color);
}

inline void draw_circle_lines(int centerX, int centerY, float radius,
                              Color color) {
  detail_arc::circle_lines(
      Vector2Type{static_cast<float>(centerX), static_cast<float>(centerY)},
      radius, color);
}

// Below one chord per quadrant raylib picks for itself, with the same halved
// heuristic as rings. Substituting ours first keeps a sector and a disc of
// the same radius on one rim, and leaves an explicit count alone.
namespace detail_arc {
inline int sector_segments(float radius, float startAngle, float endAngle,
                           int segments) {
  const float sweep = std::abs(endAngle - startAngle);
  const int min_segments = static_cast<int>(std::ceil(sweep / 90.0f));
  if (segments >= min_segments)
    return segments;
  return std::max(min_segments, arc::segments_for_sweep(radius, sweep));
}
} // namespace detail_arc

inline void draw_circle_sector(Vector2Type center, float radius,
                               float startAngle, float endAngle, int segments,
                               Color color) {
  raylib::DrawCircleSector(
      center, radius, startAngle, endAngle,
      detail_arc::sector_segments(radius, startAngle, endAngle, segments),
      color);
}

inline void draw_circle_sector_lines(Vector2Type center, float radius,
                                     float startAngle, float endAngle,
                                     int segments, Color color) {
  raylib::DrawCircleSectorLines(
      center, radius, startAngle, endAngle,
      detail_arc::sector_segments(radius, startAngle, endAngle, segments),
      color);
}

// Ellipse drawing primitives. Fixed inside raylib, like the gradient above:
// no count to pass, so only sokol's ellipses adapt.
inline void draw_ellipse(int centerX, int centerY, float radiusH, float radiusV,
                         Color color) {
  raylib::DrawEllipse(centerX, centerY, radiusH, radiusV, color);
}

inline void draw_ellipse_lines(int centerX, int centerY, float radiusH,
                               float radiusV, Color color) {
  raylib::DrawEllipseLines(centerX, centerY, radiusH, radiusV, color);
}

// Triangle drawing primitives
inline void draw_quad(const Vector2Type (&p)[4], Color color) {
  const float min_x = std::min({p[0].x, p[1].x, p[2].x, p[3].x}), max_x = std::max({p[0].x, p[1].x, p[2].x, p[3].x});
  const float min_y = std::min({p[0].y, p[1].y, p[2].y, p[3].y}), max_y = std::max({p[0].y, p[1].y, p[2].y, p[3].y});
  capture::record("quad", RectangleType{min_x, min_y, max_x - min_x, max_y - min_y}, color, "");
  const raylib::Texture2D shapes = raylib::GetShapesTexture();
  const raylib::Rectangle shapes_rec = raylib::GetShapesTextureRectangle();
  const float u = (shapes_rec.x + shapes_rec.width * 0.5f) / shapes.width;
  const float v = (shapes_rec.y + shapes_rec.height * 0.5f) / shapes.height;
  raylib::rlSetTexture(shapes.id);
  raylib::rlBegin(RL_QUADS);
  raylib::rlColor4ub(color.r, color.g, color.b, color.a);
  for (int i = 3; i >= 0; --i) {
    raylib::rlTexCoord2f(u, v);
    raylib::rlVertex2f(p[i].x, p[i].y);
  }
  raylib::rlEnd();
  raylib::rlSetTexture(0);
}

inline void draw_texture_quad(TextureType tex, const Vector2Type (&p)[4], Color tint) {
  const float min_x = std::min({p[0].x, p[1].x, p[2].x, p[3].x}), max_x = std::max({p[0].x, p[1].x, p[2].x, p[3].x});
  const float min_y = std::min({p[0].y, p[1].y, p[2].y, p[3].y}), max_y = std::max({p[0].y, p[1].y, p[2].y, p[3].y});
  capture::record("texture_quad", RectangleType{min_x, min_y, max_x - min_x, max_y - min_y}, tint, "");
  static const float uv[4][2] = {{0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f}, {0.f, 1.f}};
  raylib::rlSetTexture(tex.id);
  raylib::rlBegin(RL_QUADS);
  raylib::rlColor4ub(tint.r, tint.g, tint.b, tint.a);
  for (int i = 3; i >= 0; --i) {
    raylib::rlTexCoord2f(uv[i][0], uv[i][1]);
    raylib::rlVertex2f(p[i].x, p[i].y);
  }
  raylib::rlEnd();
  raylib::rlSetTexture(0);
}

// Either winding paints on every backend: raylib culls the screen-CW order,
// so normalize here before the call and app code can pass vertices either way.
inline void draw_triangle(Vector2Type v1, Vector2Type v2, Vector2Type v3,
                          Color color) {
  if ((v2.x - v1.x) * (v3.y - v1.y) - (v3.x - v1.x) * (v2.y - v1.y) > 0) {
    std::swap(v2, v3);
  }
  const float min_x = std::min({v1.x, v2.x, v3.x}), max_x = std::max({v1.x, v2.x, v3.x});
  const float min_y = std::min({v1.y, v2.y, v3.y}), max_y = std::max({v1.y, v2.y, v3.y});
  capture::record("triangle", RectangleType{min_x, min_y, max_x - min_x, max_y - min_y}, color, "");
  raylib::DrawTriangle(v1, v2, v3, color);
}

inline void draw_triangle_lines(Vector2Type v1, Vector2Type v2, Vector2Type v3,
                                Color color) {
  raylib::DrawTriangleLines(v1, v2, v3, color);
}

namespace detail {
// Triangles with a colour per vertex, for the shared rounded-gradient
// tessellation. The caller records the shape once, so nothing here reaches
// capture. The shapes texture is bound explicitly: bare rlBegin vertices
// otherwise sample whatever texture the last draw left bound.
inline void draw_vertex_colored_triangles(const Vector2Type *points,
                                          const Color *colors, size_t count) {
  if (count < 3)
    return;
  const raylib::Texture2D shapes = raylib::GetShapesTexture();
  const raylib::Rectangle shapes_rec = raylib::GetShapesTextureRectangle();
  const float u = (shapes_rec.x + shapes_rec.width * 0.5f) / shapes.width;
  const float v = (shapes_rec.y + shapes_rec.height * 0.5f) / shapes.height;
  raylib::rlSetTexture(shapes.id);
  raylib::rlBegin(RL_TRIANGLES);
  for (size_t i = 0; i + 2 < count; i += 3) {
    size_t order[3] = {i, i + 1, i + 2};
    const Vector2Type &a = points[i];
    if ((points[i + 1].x - a.x) * (points[i + 2].y - a.y) -
            (points[i + 2].x - a.x) * (points[i + 1].y - a.y) >
        0.f)
      std::swap(order[1], order[2]);
    for (const size_t j : order) {
      raylib::rlTexCoord2f(u, v);
      raylib::rlColor4ub(colors[j].r, colors[j].g, colors[j].b, colors[j].a);
      raylib::rlVertex2f(points[j].x, points[j].y);
    }
  }
  raylib::rlEnd();
  raylib::rlSetTexture(0);
}
} // namespace detail

// Polygon drawing primitives
inline void draw_poly(Vector2Type center, int sides, float radius,
                      float rotation, Color color) {
  raylib::DrawPoly(center, sides, radius, rotation, color);
}

inline void draw_poly_lines(Vector2Type center, int sides, float radius,
                            float rotation, Color color) {
  raylib::DrawPolyLines(center, sides, radius, rotation, color);
}

inline void draw_poly_lines_ex(Vector2Type center, int sides, float radius,
                               float rotation, float lineThick, Color color) {
  raylib::DrawPolyLinesEx(center, sides, radius, rotation, lineThick, color);
}

inline void set_mouse_cursor(int cursor_id) {
  // Headless backends have no OS window, so there is no cursor to shape.
  // raylib's SetMouseCursor drops straight into glfwSetCursor with a null
  // window, which aborts on Debug raylib builds; skip it entirely.
  if (afterhours::graphics::is_headless())
    return;
  raylib::SetMouseCursor(cursor_id);
}

inline graphics::RenderTextureType load_render_texture(int w, int h) {
  // LoadRenderTexture binds the framebuffer it made and leaves the
  // caller's unbound, so a target created in the middle of a frame -- a
  // clip target, a blur scratch -- took the rest of the batch with it.
  raylib::rlDrawRenderBatchActive();
  auto rt = raylib::LoadRenderTexture(w, h);
  if (detail_lowlevel::active_framebuffer_id() != 0)
    raylib::rlEnableFramebuffer(detail_lowlevel::active_framebuffer_id());
  else
    raylib::rlDisableFramebuffer();
  if (rt.id != 0) render_counters::note_create();
  return rt;
}

inline graphics::RenderTextureType load_render_texture_with_samples(int w, int h, int) {
  return load_render_texture(w, h);
}

inline graphics::RenderTextureType load_msaa_render_texture(int w, int h, int) {
  return load_render_texture(w, h);
}

inline void unload_render_texture(graphics::RenderTextureType &rt) {
  // A pooled target can outlive shutdown in a static, when there is no GL
  // context left to delete it from.
  if (raylib::IsWindowReady() || graphics::is_headless())
    raylib::UnloadRenderTexture(rt);
  rt = {};
}



inline void copy_screen_to_render_texture(graphics::RenderTextureType &dst, RectangleType src) {
  raylib::rlDrawRenderBatchActive();
  // The batch flush binds the batch VAO; restore the caller's VAO.
  if (detail_lowlevel::active_vertex_array_id() != 0)
    raylib::rlEnableVertexArray(detail_lowlevel::active_vertex_array_id());
  if (detail_lowlevel::active_framebuffer_id() != 0)
    raylib::rlEnableFramebuffer(detail_lowlevel::active_framebuffer_id());
  raylib::rlBindFramebuffer(RL_READ_FRAMEBUFFER, 0);
  raylib::rlBindFramebuffer(RL_DRAW_FRAMEBUFFER, dst.id);
  raylib::rlBlitFramebuffer(static_cast<int>(src.x), static_cast<int>(src.y), static_cast<int>(src.x + src.width),
                            static_cast<int>(src.y + src.height), 0, 0, dst.texture.width, dst.texture.height, 0x00004000);
  raylib::rlBindFramebuffer(RL_READ_FRAMEBUFFER, 0);
  raylib::rlBindFramebuffer(RL_DRAW_FRAMEBUFFER, 0);
}

inline void draw_render_texture(const graphics::RenderTextureType &rt, float x,
                                float y, Color tint) {
  raylib::DrawTextureRec(
      rt.texture,
      {0, 0, static_cast<float>(rt.texture.width),
       -static_cast<float>(rt.texture.height)},
      {x, y}, tint);
}

inline void draw_texture_rec(TextureType tex, RectangleType src,
                             Vector2Type pos, Color tint) {
  raylib::DrawTextureRec(tex, src, pos, tint);
}

// Creation options and sampling by texture id: raylib's handle is its
// own struct, and it won't say what sampling a texture carries either.
// Erased on unload, since ids are reused. A texture we never set up is
// point-sampled with one mip level, which is what rlLoadTexture leaves.
inline std::unordered_map<unsigned int, TextureOptions> &
known_texture_options() {
  static std::unordered_map<unsigned int, TextureOptions> m;
  return m;
}
inline std::unordered_map<unsigned int, sampling::State> &
known_texture_sampling() {
  static std::unordered_map<unsigned int, sampling::State> m;
  return m;
}

inline sampling::State known_sampling(TextureType tex) {
  const auto &m = known_texture_sampling();
  const auto it = m.find(tex.id);
  return it == m.end() ? sampling::State{sampling::FILTER_POINT, 1}
                       : it->second;
}

inline int known_texture_filter(TextureType tex) {
  return known_sampling(tex).filter;
}

namespace detail_sampling {
// Put a whole sampling state on a texture, and say what actually landed.
//
// Order matters more than it looks. rlTextureParameters resets
// GL_TEXTURE_MAX_ANISOTROPY to 1 at the top of every call, whatever parameter
// you came to set, so anisotropy has to go last or the next wrap change takes
// it away again. SetTextureFilter is no help either: its ANISOTROPIC_4X/8X/16X
// cases set the anisotropy and leave the min and mag filters exactly as they
// were, so a point-sampled texture stays point-sampled at 16x.
//
// We also can't hand raylib an arbitrary level through SetTextureFilter, since
// its enum only names 4, 8 and 16. RL_TEXTURE_FILTER_ANISOTROPIC takes the
// number directly, so that's the call, and rlgl clamps it to the device.
//
// A texture with one mip level can't blend between levels or sample a
// stretched footprint. Generating the chain here is what makes trilinear and
// anisotropy mean something on this backend, rather than a filter name the GL
// driver quietly can't honour; sokol builds its chain at load.
inline sampling::State apply(TextureType &tex, sampling::State wanted,
                             bool generate_mips = true) {
  if (tex.id == 0)
    return wanted;
  const auto known = known_texture_options().find(tex.id);
  const bool said_no_mips =
      known != known_texture_options().end() && !known->second.mipmaps;
  if (generate_mips && !said_no_mips &&
      wanted.filter == sampling::FILTER_TRILINEAR && tex.mipmaps <= 1)
    raylib::GenTextureMipmaps(&tex);
  if (wanted.filter == sampling::FILTER_TRILINEAR && tex.mipmaps <= 1) {
    // Mipmaps didn't generate (a 1x1 texture has nowhere to go, and NPOT can
    // refuse on old GL). Downgrade rather than leave GL_LINEAR_MIPMAP_LINEAR
    // on an incomplete texture, which samples black.
    wanted = {sampling::FILTER_BILINEAR, 1};
  }
  raylib::SetTextureFilter(tex, wanted.filter);
  if (wanted.anisotropy > 1)
    raylib::rlTextureParameters(tex.id, RL_TEXTURE_FILTER_ANISOTROPIC,
                                wanted.anisotropy);
  known_texture_sampling()[tex.id] = wanted;
  if (auto it = known_texture_options().find(tex.id);
      it != known_texture_options().end()) {
    it->second.filter = static_cast<TextureFilter>(wanted.filter);
    it->second.anisotropy = wanted.anisotropy;
    it->second.mipmaps = tex.mipmaps > 1;
  }
  return wanted;
}
} // namespace detail_sampling

inline void draw_texture_pro(TextureType tex, RectangleType src, RectangleType dest,
                             Vector2Type origin, float rotation, Color tint,
                             int filter) {
  const sampling::State saved = known_sampling(tex);
  if (filter >= 0) {
    // The whole state, not the filter alone: a per-draw trilinear override
    // shouldn't strip the anisotropy the texture was given, and restoring
    // only the filter wouldn't put it back either.
    const sampling::State wanted = sampling::with_filter(saved, filter);
    if (!(wanted == saved)) {
      raylib::rlDrawRenderBatchActive();
      detail_sampling::apply(tex, wanted, /*generate_mips=*/false);
      raylib::DrawTexturePro(tex, src, dest, origin, rotation, tint);
      raylib::rlDrawRenderBatchActive();
      detail_sampling::apply(tex, saved, /*generate_mips=*/false);
      return;
    }
  }
  raylib::DrawTexturePro(tex, src, dest, origin, rotation, tint);
}

namespace raylib_rounded_detail {
inline bool fan(unsigned int texture_id, RectangleType dest, float u0,
                float v0, float u1, float v1,
                const std::vector<Vector2Type> &points, Color tint,
                const std::vector<Vector2Type> &texture_points = {},
                std::optional<Vector2Type> centre_texture = std::nullopt) {
  if (!texture_id || !(dest.width > 0.f) || !(dest.height > 0.f) ||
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
    raylib::rlTexCoord2f(
        u0 + (texture_at.x - dest.x) / dest.width * (u1 - u0),
        v0 + (texture_at.y - dest.y) / dest.height * (v1 - v0));
    raylib::rlColor4ub(tint.r, tint.g, tint.b, tint.a);
    raylib::rlVertex2f(at.x, at.y);
  };
  const auto point_vertex = [&](size_t i) {
    const size_t at = ordered_index(i);
    vertex(points[at], mapped ? texture_points[at] : points[at]);
  };
  capture::record("texture_rounded", drawn, tint);
  raylib::rlDrawRenderBatchActive();
  raylib::rlSetTexture(texture_id);
  // Quads, degenerate: raylib's batch does not carry a texture through
  // RL_TRIANGLES, and the fan comes out white.
  raylib::rlBegin(RL_QUADS);
  raylib::rlColor4ub(tint.r, tint.g, tint.b, tint.a);
  for (size_t i = 0; i < points.size(); ++i) {
    // Raylib culls the screen-clockwise order the perimeter walks.
    vertex(centre, centre_texture.value_or(centre));
    point_vertex((i + 1) % points.size());
    point_vertex(i);
    point_vertex(i);
  }
  raylib::rlEnd();
  raylib::rlDrawRenderBatchActive();
  raylib::rlSetTexture(0);
  return true;
}
} // namespace raylib_rounded_detail

namespace raylib_rounded_detail {
inline bool fan(unsigned int texture_id, RectangleType dest, float u0,
                float v0, float u1, float v1, float radius,
                std::bitset<4> corners, Color tint, int segments) {
  return fan(texture_id, dest, u0, v0, u1, v1,
             rounded_rect::perimeter(dest, radius, corners, segments), tint);
}
} // namespace raylib_rounded_detail

inline bool draw_texture_rounded(TextureType tex, RectangleType src,
                                 RectangleType dest, float radius_px,
                                 std::bitset<4> corners, Color tint,
                                 int segments = 12) {
  if (tex.width <= 0 || tex.height <= 0)
    return false;
  return raylib_rounded_detail::fan(
      tex.id, dest, src.x / tex.width, src.y / tex.height,
      (src.x + src.width) / tex.width, (src.y + src.height) / tex.height,
      radius_px, corners, tint, segments);
}

inline bool draw_render_texture_rounded(const graphics::RenderTextureType &rt,
                                        RectangleType src, RectangleType dest,
                                        float radius_px,
                                        std::bitset<4> corners, Color tint,
                                        int segments = 12) {
  if (rt.texture.width <= 0 || rt.texture.height <= 0)
    return false;
  // A raylib render texture is bottom-up; src is in the coordinates it was
  // drawn in, so v runs the other way.
  return raylib_rounded_detail::fan(
      rt.texture.id, dest, src.x / rt.texture.width,
      1.f - src.y / rt.texture.height,
      (src.x + src.width) / rt.texture.width,
      1.f - (src.y + src.height) / rt.texture.height, radius_px, corners,
      tint, segments);
}

inline bool draw_texture_rounded(TextureType tex, RectangleType src,
                                 RectangleType dest, CornerShape shape,
                                 Color tint, int segments = 12) {
  if (tex.width <= 0 || tex.height <= 0)
    return false;
  return raylib_rounded_detail::fan(
      tex.id, dest, src.x / tex.width, src.y / tex.height,
      (src.x + src.width) / tex.width, (src.y + src.height) / tex.height,
      rounded_rect::perimeter(dest, shape, segments), tint);
}

inline bool draw_render_texture_rounded(const graphics::RenderTextureType &rt,
                                        RectangleType src, RectangleType dest,
                                        CornerShape shape, Color tint,
                                        int segments = 12) {
  if (rt.texture.width <= 0 || rt.texture.height <= 0)
    return false;
  return raylib_rounded_detail::fan(
      rt.texture.id, dest, src.x / rt.texture.width,
      1.f - src.y / rt.texture.height,
      (src.x + src.width) / rt.texture.width,
      1.f - (src.y + src.height) / rt.texture.height,
      rounded_rect::perimeter(dest, shape, segments), tint);
}

inline bool draw_render_texture_polygon(
    const graphics::RenderTextureType &rt, RectangleType src,
    RectangleType bounds, const std::vector<Vector2Type> &points, Color tint) {
  if (rt.texture.width <= 0 || rt.texture.height <= 0)
    return false;
  return raylib_rounded_detail::fan(
      rt.texture.id, bounds, src.x / rt.texture.width,
      1.f - src.y / rt.texture.height,
      (src.x + src.width) / rt.texture.width,
      1.f - (src.y + src.height) / rt.texture.height, points, tint);
}

// Layout points with separate texture points, for a fan drawn under a
// matrix and its clip masks while sampling screen-space backdrop pixels.
inline bool draw_render_texture_polygon(
    const graphics::RenderTextureType &rt, RectangleType src,
    RectangleType bounds, const std::vector<Vector2Type> &points,
    const std::vector<Vector2Type> &texture_points,
    Vector2Type centre_texture, Color tint) {
  if (rt.texture.width <= 0 || rt.texture.height <= 0)
    return false;
  return raylib_rounded_detail::fan(
      rt.texture.id, bounds, src.x / rt.texture.width,
      1.f - src.y / rt.texture.height,
      (src.x + src.width) / rt.texture.width,
      1.f - (src.y + src.height) / rt.texture.height, points, tint,
      texture_points, centre_texture);
}

// One separable pass, or an exact copy when the direction is zero, from a
// physical top-left region of src into dst, which must be the active
// target. The kernel is resources/shaders/blur.fs, carried here so glass
// does not depend on an app having shipped the resources directory.
inline bool blur_render_texture_region(const graphics::RenderTextureType &src,
                                       const graphics::RenderTextureType &dst,
                                       RectangleType src_rect,
                                       RectangleType dest_rect,
                                       Vector2Type direction,
                                       float saturation = 1.f) {
  if (src.texture.width <= 0 || src.texture.height <= 0 ||
      dst.texture.width <= 0 || dst.texture.height <= 0)
    return false;
  struct BlurShader {
    raylib::Shader shader{};
    int direction = -1;
    int saturation = -1;
    std::uint64_t epoch = 0;
    bool tried = false;
  };
  static BlurShader blur;
  if (blur.epoch != graphics::context_epoch()) {
    blur = {};
    blur.epoch = graphics::context_epoch();
  }
  if (!blur.tried) {
    blur.tried = true;
    blur.shader = raylib::LoadShaderFromMemory(nullptr, R"GLSL(
#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform vec2 direction;
uniform float saturation;
out vec4 finalColor;
vec4 tap(float offset) {
    return texture(texture0, clamp(fragTexCoord + direction * offset, 0.0, 1.0));
}
void main() {
    vec4 sum = tap(0.0) * 0.2270270270;
    sum += tap(1.3846153846) * 0.3162162162;
    sum += tap(-1.3846153846) * 0.3162162162;
    sum += tap(3.2307692308) * 0.0702702703;
    sum += tap(-3.2307692308) * 0.0702702703;
    float grey = dot(sum.rgb, vec3(0.2126, 0.7152, 0.0722));
    sum.rgb = grey + (sum.rgb - grey) * saturation;
    finalColor = sum * colDiffuse * fragColor;
}
)GLSL");
    if (blur.shader.id != 0) {
      blur.direction = raylib::GetShaderLocation(blur.shader, "direction");
      blur.saturation = raylib::GetShaderLocation(blur.shader, "saturation");
    }
  }
  if (blur.shader.id == 0)
    return false;
  raylib::SetTextureFilter(src.texture, raylib::TEXTURE_FILTER_BILINEAR);
  raylib::SetTextureWrap(src.texture, raylib::TEXTURE_WRAP_CLAMP);
  const float dir[2] = {direction.x, direction.y};
  raylib::SetShaderValue(blur.shader, blur.direction, dir,
                         raylib::SHADER_UNIFORM_VEC2);
  raylib::SetShaderValue(blur.shader, blur.saturation, &saturation,
                         raylib::SHADER_UNIFORM_FLOAT);
  blend::Separate replace;
  replace.src_rgb = blend::Factor::One;
  replace.dst_rgb = blend::Factor::Zero;
  replace.src_alpha = blend::Factor::One;
  replace.dst_alpha = blend::Factor::Zero;
  blend_separate_scope writing(replace);
  graphics::begin_shader_mode(blur.shader);
  // Bottom-up, as every raylib render texture is.
  raylib::DrawTexturePro(
      src.texture,
      RectangleType{src_rect.x,
                    src.texture.height - src_rect.y - src_rect.height,
                    src_rect.width, -src_rect.height},
      dest_rect, Vector2Type{0, 0}, 0.f, Color{255, 255, 255, 255});
  graphics::end_shader_mode();
  return true;
}

inline graphics::RenderTextureType *active_render_texture() {
  const auto &stack = texture_mode_stack();
  return stack.empty() ? nullptr : stack.back().rt;
}

inline bool capture_render_texture(const graphics::RenderTextureType &rt,
                                   const std::filesystem::path &path) {
  raylib::Image img = raylib::LoadImageFromTexture(rt.texture);
  if (img.data == nullptr) { // readback failed (invalid/unloaded texture)
    log_error("capture_frame: texture readback returned a null image "
              "(invalid/unloaded render texture)");
    return false;
  }
  raylib::ImageFlipVertical(&img);
  bool ok = raylib::ExportImage(img, path.string().c_str());
  raylib::UnloadImage(img);
  return ok;
}

inline std::optional<RGBACapture>
capture_render_texture_rgba(const graphics::RenderTextureType &rt) {
  if (rt.texture.id == 0) return std::nullopt;
  raylib::Image img = raylib::LoadImageFromTexture(rt.texture);
  if (!img.data) return std::nullopt;
  raylib::ImageFlipVertical(&img);
  raylib::ImageFormat(&img, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
  if (!img.data || img.width <= 0 || img.height <= 0) {
    raylib::UnloadImage(img);
    return std::nullopt;
  }
  const auto *bytes = static_cast<const uint8_t *>(img.data);
  const auto size = static_cast<size_t>(img.width) * static_cast<size_t>(img.height) * 4;
  RGBACapture result{img.width, img.height, {bytes, bytes + size}};
  raylib::UnloadImage(img);
  return result;
}

inline std::optional<PNGCapture>
capture_render_texture_png(const graphics::RenderTextureType &rt) {
  if (rt.texture.id == 0) return std::nullopt;
  raylib::Image img = raylib::LoadImageFromTexture(rt.texture);
  if (img.data == nullptr)
    return {};
  raylib::ImageFlipVertical(&img);
  int file_size = 0;
  unsigned char *png_data =
      raylib::ExportImageToMemory(img, ".png", &file_size);
  std::vector<uint8_t> result;
  if (png_data && file_size > 0) {
    result.assign(png_data, png_data + file_size);
    raylib::MemFree(png_data);
  }
  raylib::UnloadImage(img);
  if (result.empty()) return std::nullopt;
  return PNGCapture{std::move(result)};
}

inline std::vector<uint8_t>
capture_render_texture_to_memory(const graphics::RenderTextureType &rt) {
  auto result = capture_render_texture_png(rt);
  if (!result) return {};
  return std::move(result->bytes);
}

inline std::vector<uint8_t> capture_screen_to_memory() {
  raylib::Image img = raylib::LoadImageFromScreen();
  int file_size = 0;
  unsigned char *png_data =
      raylib::ExportImageToMemory(img, ".png", &file_size);
  std::vector<uint8_t> result;
  if (png_data && file_size > 0) {
    result.assign(png_data, png_data + file_size);
    raylib::MemFree(png_data);
  }
  raylib::UnloadImage(img);
  return result;
}

inline constexpr int TEXTURE_FILTER_POINT = raylib::TEXTURE_FILTER_POINT;
inline constexpr int TEXTURE_FILTER_BILINEAR = raylib::TEXTURE_FILTER_BILINEAR;
inline constexpr int TEXTURE_FILTER_TRILINEAR =
    raylib::TEXTURE_FILTER_TRILINEAR;
inline constexpr int TEXTURE_WRAP_REPEAT = raylib::TEXTURE_WRAP_REPEAT;
inline constexpr int TEXTURE_WRAP_CLAMP = raylib::TEXTURE_WRAP_CLAMP;
inline constexpr int TEXTURE_WRAP_MIRROR_REPEAT =
    raylib::TEXTURE_WRAP_MIRROR_REPEAT;

namespace raylib_texture_detail {
inline void apply_options(TextureType &texture, TextureOptions wanted) {
  const TextureOptions options = texture_option_detail::resolved(wanted);
  if (options.mipmaps && texture.mipmaps <= 1)
    raylib::GenTextureMipmaps(&texture);
  // Wrap before sampling: rlTextureParameters resets anisotropy to 1.
  raylib::SetTextureWrap(texture, static_cast<int>(options.wrap));
  known_texture_options()[texture.id] = options;
  detail_sampling::apply(
      texture, {static_cast<int>(options.filter), options.anisotropy},
      /*generate_mips=*/false);
}
} // namespace raylib_texture_detail

inline TextureType load_texture(const char *path, TextureOptions options) {
  auto texture = raylib::LoadTexture(path);
  if (texture.id != 0) {
    render_counters::note_create();
    raylib_texture_detail::apply_options(texture, options);
  }
  return texture;
}

// Trilinear by default, matching sokol, where the loaders below have always
// taken a filter and this one hadn't. Raylib leaves a fresh texture
// point-sampled with a single mip level, so an icon atlas loaded this way was
// nearest-neighbour on raylib and bilinear-with-mips on sokol -- the two
// backends didn't even agree about the default, let alone about quality.
// Generating the chain costs a third more texture memory, which is the price
// sokol already pays on every load. set_texture_filter(tex,
// TEXTURE_FILTER_POINT) gets square texels back.
inline TextureType load_texture(const char *path) {
  auto texture = raylib::LoadTexture(path);
  if (texture.id != 0) {
    render_counters::note_create();
    raylib_texture_detail::apply_options(
        texture, TextureOptions{true, TextureFilter::Trilinear,
                                TextureWrap::Repeat});
  }
  return texture;
}

inline TextureOptions texture_options(const TextureType &texture) {
  const auto it = known_texture_options().find(texture.id);
  TextureOptions options =
      it == known_texture_options().end()
          ? TextureOptions{false, TextureFilter::Point, TextureWrap::Repeat}
          : it->second;
  if (it == known_texture_options().end()) {
    const sampling::State state = known_sampling(texture);
    options.filter = static_cast<TextureFilter>(state.filter);
    options.anisotropy = state.anisotropy;
  }
  options.mipmaps = texture.mipmaps > 1;
  return options;
}
inline int texture_mip_levels(const TextureType &texture) {
  return texture.mipmaps;
}
// Raylib generates the chain on the GPU, so the CPU builds none of it. The
// cost this counts on sokol is real there and absent here.
inline std::uint64_t texture_mip_texels_built() { return 0; }

// Uploading needs a live GL context: a window, or the headless session.
inline bool texture_is_usable() {
  return raylib::IsWindowReady() || graphics::is_headless();
}

inline TextureType load_texture_from_rgba(const std::uint8_t *rgba, int w,
                                          int h, TextureOptions options) {
  if (rgba == nullptr || w <= 0 || h <= 0) {
    log_error("load_texture_from_rgba: invalid pixel data ({}x{})", w, h);
    std::abort();
  }
  raylib::Image image{const_cast<std::uint8_t *>(rgba), w, h, 1,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  TextureType texture = raylib::LoadTextureFromImage(image);
  if (texture.id == 0) {
    log_error("load_texture_from_rgba: upload failed ({}x{})", w, h);
    return texture;
  }
  render_counters::note_create();
  raylib_texture_detail::apply_options(texture, options);
  return texture;
}

inline TextureType load_texture_from_rgba(const std::uint8_t *rgba, int w,
                                          int h,
                                          int filter = TEXTURE_FILTER_TRILINEAR) {
  // Trilinear (or raylib's anisotropic names) gets the chain it needs;
  // an explicit point or bilinear caller did not ask for one. Wrap keeps
  // raylib's own repeat default.
  const sampling::State state = sampling::from_filter(filter);
  return load_texture_from_rgba(
      rgba, w, h,
      TextureOptions{state.filter == sampling::FILTER_TRILINEAR,
                     static_cast<TextureFilter>(state.filter),
                     TextureWrap::Repeat, state.anisotropy});
}

inline bool update_texture_rgba(TextureType texture,
                                std::span<const uint8_t> rgba,
                                std::optional<RectangleType> rect = std::nullopt) {
  if (texture.id == 0) return false;
  int width = texture.width;
  int height = texture.height;
  if (rect) {
    if (rect->x < 0 || rect->y < 0 || rect->width <= 0 || rect->height <= 0 ||
        rect->x + rect->width > texture.width ||
        rect->y + rect->height > texture.height) {
      return false;
    }
    width = static_cast<int>(rect->width);
    height = static_cast<int>(rect->height);
  }
  const auto needed =
      static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
  if (rgba.size() < needed) return false;
  if (rect) {
    raylib::UpdateTextureRec(texture, *rect, rgba.data());
  } else {
    raylib::UpdateTexture(texture, rgba.data());
  }
  // An update writes level zero only. A mipped texture left there samples
  // last frame's chain whenever it minifies, which is worse than no mips;
  // regeneration is the GPU's here, whole-chain even for a rect.
  if (texture.mipmaps > 1)
    raylib::GenTextureMipmaps(&texture);
  return true;
}

inline std::optional<RGBACapture>
read_texture_rgba(TextureType texture,
                  std::optional<RectangleType> rect = std::nullopt,
                  bool flip = false) {
  if (texture.id == 0) return std::nullopt;
  raylib::Image img = raylib::LoadImageFromTexture(texture);
  if (!img.data) return std::nullopt;
  raylib::ImageFormat(&img, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
  if (!img.data || img.width <= 0 || img.height <= 0) {
    raylib::UnloadImage(img);
    return std::nullopt;
  }
  if (rect) {
    if (rect->x < 0 || rect->y < 0 || rect->width <= 0 || rect->height <= 0 ||
        rect->x + rect->width > img.width ||
        rect->y + rect->height > img.height) {
      raylib::UnloadImage(img);
      return std::nullopt;
    }
    raylib::ImageCrop(&img, *rect);
  }
  if (flip) raylib::ImageFlipVertical(&img);
  const auto *bytes = static_cast<const uint8_t *>(img.data);
  const auto size =
      static_cast<size_t>(img.width) * static_cast<size_t>(img.height) * 4;
  RGBACapture result{img.width, img.height, {bytes, bytes + size}};
  raylib::UnloadImage(img);
  return result;
}

inline void unload_texture(TextureType &texture) {
  if (texture.id != 0) {
    known_texture_options().erase(texture.id);
    // GL hands texture ids back, so a remembered state would otherwise
    // describe whatever gets that id next.
    known_texture_sampling().erase(texture.id);
    raylib::UnloadTexture(texture);
    texture = TextureType{};
  }
}

inline void gen_texture_mipmaps(TextureType &texture) {
  if (texture.id != 0) {
    raylib::GenTextureMipmaps(&texture);
    if (auto it = known_texture_options().find(texture.id);
        it != known_texture_options().end())
      it->second.mipmaps = texture.mipmaps > 1;
    // SetTextureFilter reads texture.mipmaps to decide whether bilinear means
    // the closest level or the only one, so a chain arriving later has to be
    // followed by re-applying the state.
    detail_sampling::apply(texture, known_sampling(texture));
  }
}

// See the sokol header, or texture_sampling.h, for why these two can't be
// independent. Raylib's own TEXTURE_FILTER_ANISOTROPIC_4X/8X/16X are accepted
// here and mean trilinear at that level, which is more than SetTextureFilter
// does with them on its own.
inline void set_texture_filter(TextureType &texture, int filter) {
  if (texture.id != 0)
    detail_sampling::apply(
        texture, sampling::with_filter(known_sampling(texture), filter));
}

inline void set_texture_anisotropy(TextureType &texture, int anisotropy) {
  if (texture.id != 0)
    detail_sampling::apply(texture, sampling::with_anisotropy(
                                        known_sampling(texture), anisotropy));
}

inline int texture_anisotropy(const TextureType &texture) {
  return known_sampling(texture).anisotropy;
}

inline int texture_filter(const TextureType &texture) {
  return known_sampling(texture).filter;
}

inline void set_texture_wrap(TextureType &texture, int wrap) {
  if (texture.id != 0) {
    raylib::SetTextureWrap(texture, wrap);
    if (auto it = known_texture_options().find(texture.id);
        it != known_texture_options().end())
      it->second.wrap = static_cast<TextureWrap>(wrap);
    // rlTextureParameters resets anisotropy to 1 before it sets anything, the
    // wrap included. Without this, changing a floor texture to repeat would
    // quietly take away the anisotropy it was repeating for.
    const sampling::State state = known_sampling(texture);
    if (state.anisotropy > 1)
      raylib::rlTextureParameters(texture.id, RL_TEXTURE_FILTER_ANISOTROPIC,
                                  state.anisotropy);
  }
}

inline void draw_fps(int x, int y) { raylib::DrawFPS(x, y); }

inline TextureType
load_texture_with_color_key(const char *path, const Color key,
                            const Color replacement,
                            int filter = TEXTURE_FILTER_TRILINEAR) {
  raylib::Image img = raylib::LoadImage(path);
  if (img.data == nullptr) {
    return TextureType{};
  }
  raylib::ImageColorReplace(&img, key, replacement);
  TextureType texture = raylib::LoadTextureFromImage(img);
  raylib::UnloadImage(img);
  if (texture.id != 0) {
    render_counters::note_create();
    detail_sampling::apply(texture, sampling::from_filter(filter));
  }
  return texture;
}


namespace detail_lowlevel {

inline void backend_matrix_mode(MatrixMode mode) {
  switch (mode) {
  case MatrixMode::Modelview: raylib::rlMatrixMode(RL_MODELVIEW); break;
  case MatrixMode::Projection: raylib::rlMatrixMode(RL_PROJECTION); break;
  case MatrixMode::Texture: raylib::rlMatrixMode(RL_TEXTURE); break;
  }
}
inline void backend_push_matrix() {
  if (state().mode == MatrixMode::Modelview)
    raylib_transform_detail::push();
  else
    raylib::rlPushMatrix();
}
inline void backend_pop_matrix() {
  if (state().mode == MatrixMode::Modelview)
    raylib_transform_detail::pop();
  else
    raylib::rlPopMatrix();
}
inline void backend_load_identity() { raylib::rlLoadIdentity(); }
inline void backend_load_matrix(MatrixType m) {
  const float matf[16] = {m.m0, m.m1, m.m2, m.m3, m.m4, m.m5, m.m6, m.m7,
                          m.m8, m.m9, m.m10, m.m11, m.m12, m.m13, m.m14, m.m15};
  raylib::rlLoadIdentity();
  raylib::rlMultMatrixf(matf);
}
inline void backend_mult_matrix(MatrixType m) {
  const float matf[16] = {m.m0, m.m1, m.m2, m.m3, m.m4, m.m5, m.m6, m.m7,
                          m.m8, m.m9, m.m10, m.m11, m.m12, m.m13, m.m14, m.m15};
  raylib::rlMultMatrixf(matf);
}
inline MatrixType backend_get_matrix_modelview() {
  return raylib::rlGetMatrixModelview();
}
inline MatrixType backend_get_matrix_projection() {
  return raylib::rlGetMatrixProjection();
}
inline MatrixType backend_get_matrix_transform() {
  return raylib::rlGetMatrixTransform();
}
inline void backend_set_clip_planes(float near_plane, float far_plane) {
  raylib::rlSetClipPlanes(near_plane, far_plane);
}
inline void backend_set_clear_color(Color color) {
  raylib::rlClearColor(color.r, color.g, color.b, color.a);
}
inline void backend_clear_screen_buffers(Color) {
  raylib::rlClearScreenBuffers();
}
inline bool backend_clear_depth() {
  // rlgl only offers rlClearScreenBuffers, which takes the colour with it,
  // so this is the one GL call the library makes for itself (::glClear,
  // declared at the top of this file).
  constexpr unsigned int DEPTH_BUFFER_BIT = 0x00000100;
  raylib::rlDrawRenderBatchActive();
  // The flush drops the framebuffer binding, so put the render target back
  // before clearing or the clear lands on the default framebuffer.
  if (active_framebuffer_id() != 0)
    raylib::rlEnableFramebuffer(active_framebuffer_id());
  // A disabled depth mask makes glClear a no-op for depth.
  raylib::rlEnableDepthMask();
  ::glClear(DEPTH_BUFFER_BIT);
  return true;
}
// rlgl only organizes vertices as LINES/TRIANGLES/QUADS: Points and
// strips accumulate here and expand on end_draw.
struct StripVertex {
  float x, y, z, u, v, nx, ny, nz;
  std::uint8_t r, g, b, a;
};
inline DrawMode &strip_mode() {
  static DrawMode m = DrawMode::Triangles;
  return m;
}
inline std::vector<StripVertex> &strip_vertices() {
  static std::vector<StripVertex> v;
  return v;
}
inline StripVertex &strip_current() {
  static StripVertex cur{0, 0, 0, 0, 0, 0, 0, 1, 255, 255, 255, 255};
  return cur;
}
inline bool strip_accumulating() {
  const DrawMode m = strip_mode();
  return m == DrawMode::Points || m == DrawMode::LineStrip ||
         m == DrawMode::TriangleStrip;
}
inline void emit_strip_vertex(const StripVertex &v) {
  // rlgl emits in the order texcoord, normal, color, vertex.
  raylib::rlTexCoord2f(v.u, v.v);
  raylib::rlNormal3f(v.nx, v.ny, v.nz);
  raylib::rlColor4ub(v.r, v.g, v.b, v.a);
  raylib::rlVertex3f(v.x, v.y, v.z);
}

inline void backend_begin_draw(DrawMode mode) {
  strip_mode() = mode;
  strip_vertices().clear();
  switch (mode) {
  case DrawMode::Lines: raylib::rlBegin(RL_LINES); break;
  case DrawMode::Triangles: raylib::rlBegin(RL_TRIANGLES); break;
  case DrawMode::Quads: raylib::rlBegin(RL_QUADS); break;
  default: break; // accumulated, emitted on end_draw
  }
}
inline void backend_end_draw() {
  if (!strip_accumulating()) {
    raylib::rlEnd();
    return;
  }
  const auto &verts = strip_vertices();
  if (strip_mode() == DrawMode::Points) {
    raylib::rlBegin(RL_TRIANGLES);
    for (const auto &v : verts) {
      emit_strip_vertex(v);
      emit_strip_vertex(v);
      emit_strip_vertex(v);
    }
    raylib::rlEnd();
  } else if (strip_mode() == DrawMode::LineStrip) {
    raylib::rlBegin(RL_LINES);
    for (size_t i = 1; i < verts.size(); i++) {
      emit_strip_vertex(verts[i - 1]);
      emit_strip_vertex(verts[i]);
    }
    raylib::rlEnd();
  } else {
    raylib::rlBegin(RL_TRIANGLES);
    for (size_t i = 2; i < verts.size(); i++) {
      emit_strip_vertex(verts[i - 2]);
      emit_strip_vertex(verts[i - 1]);
      emit_strip_vertex(verts[i]);
    }
    raylib::rlEnd();
  }
  strip_vertices().clear();
}
inline void backend_vertex3f(float x, float y, float z) {
  if (strip_accumulating()) {
    StripVertex v = strip_current();
    v.x = x;
    v.y = y;
    v.z = z;
    strip_vertices().push_back(v);
    return;
  }
  raylib::rlVertex3f(x, y, z);
}
inline void backend_tex_coord2f(float u, float v) {
  strip_current().u = u;
  strip_current().v = v;
  if (!strip_accumulating())
    raylib::rlTexCoord2f(u, v);
}
inline void backend_color4ub(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                             std::uint8_t a) {
  strip_current().r = r;
  strip_current().g = g;
  strip_current().b = b;
  strip_current().a = a;
  if (!strip_accumulating())
    raylib::rlColor4ub(r, g, b, a);
}
inline void backend_normal3f(float x, float y, float z) {
  strip_current().nx = x;
  strip_current().ny = y;
  strip_current().nz = z;
  if (!strip_accumulating())
    raylib::rlNormal3f(x, y, z);
}
inline std::uint32_t &bound_draw_texture() {
  static std::uint32_t id = 0;
  return id;
}
inline void backend_set_draw_texture(TextureType texture) {
  bound_draw_texture() = texture.id;
  raylib::rlSetTexture(texture.id);
}
inline void backend_flush_draw_batch() { raylib::rlDrawRenderBatchActive(); }
inline bool backend_check_draw_batch_limit(int vertices) {
  return raylib::rlCheckRenderBatchLimit(vertices);
}
inline void backend_set_depth_test(bool enabled) {
  if (enabled) raylib::rlEnableDepthTest(); else raylib::rlDisableDepthTest();
}
inline void backend_set_depth_mask(bool enabled) {
  if (enabled) raylib::rlEnableDepthMask(); else raylib::rlDisableDepthMask();
}
inline void backend_set_culling(bool enabled) {
  if (enabled) raylib::rlEnableBackfaceCulling();
  else raylib::rlDisableBackfaceCulling();
}
inline void backend_enable_texture(TextureType texture) {
  raylib::rlEnableTexture(texture.id);
}
inline void backend_disable_texture() { raylib::rlDisableTexture(); }
inline void backend_active_texture_slot(int slot) {
  raylib::rlActiveTextureSlot(slot);
}
inline void backend_enable_texture_cubemap(TextureType texture) {
  raylib::rlEnableTextureCubemap(texture.id);
}
inline void backend_disable_texture_cubemap() {
  raylib::rlDisableTextureCubemap();
}
inline std::uint32_t &current_shader_id() {
  static std::uint32_t id = 0;
  return id;
}
inline void backend_enable_shader(graphics::ShaderType shader) {
  current_shader_id() = shader.id;
  raylib::rlEnableShader(shader.id);
}
inline void backend_disable_shader() {
  current_shader_id() = 0;
  raylib::rlDisableShader();
}
inline void prepare_vao_draw() {
  // Direct VAO draws bypass the render batch, which normally binds the
  // default shader/texture and uploads MVP. Flush pending batch draws
  // first (drawing over an unflushed batch corrupts framebuffer state),
  // then do the same here when no custom shader is enabled.
  raylib::rlDrawRenderBatchActive();
  // The batch flush binds the batch VAO and drops the FBO binding;
  // restore both before the direct draw.
  if (active_vertex_array_id() != 0)
    raylib::rlEnableVertexArray(active_vertex_array_id());
  if (active_framebuffer_id() != 0)
    raylib::rlEnableFramebuffer(active_framebuffer_id());
  if (current_shader_id() == 0)
    raylib::rlEnableShader(raylib::rlGetShaderIdDefault());
  const int *locs = raylib::rlGetShaderLocsDefault();
  // rlGetMatrixTransform is rlgl's pushed transform, not the MVP: the
  // batch computes projection*modelview at draw time, so do the same.
  raylib::rlSetUniformMatrix(
      locs[raylib::RL_SHADER_LOC_MATRIX_MVP],
      matrix_multiply(raylib::rlGetMatrixModelview(),
                             raylib::rlGetMatrixProjection()));
  // The batch normally uploads colDiffuse per drawcall; direct draws
  // must set it or the fragment multiplies by black.
  const float diffuse[4] = {1.f, 1.f, 1.f, 1.f};
  raylib::rlSetUniform(locs[raylib::RL_SHADER_LOC_COLOR_DIFFUSE], diffuse,
                       raylib::RL_SHADER_UNIFORM_VEC4, 1);
  // rlSetTexture only records batch state; direct draws need the GL
  // binding itself, which rlEnableTexture performs.
  raylib::rlEnableTexture(bound_draw_texture() != 0
                              ? bound_draw_texture()
                              : raylib::rlGetTextureIdDefault());
}


inline std::uint32_t backend_load_vertex_buffer(
    std::span<const std::uint8_t> bytes, bool dynamic) {
  return raylib::rlLoadVertexBuffer(bytes.data(),
                                    static_cast<int>(bytes.size()), dynamic);
}
inline std::unordered_set<std::uint32_t> &element_buffers() {
  static std::unordered_set<std::uint32_t> ids;
  return ids;
}
// Our element buffers hold uint32 indices; rlgl draws read uint16.
inline std::vector<std::uint16_t> to_u16_indices(
    std::span<const std::uint8_t> bytes) {
  std::vector<std::uint16_t> out;
  const size_t count = bytes.size() / 4;
  out.reserve(count);
  for (size_t i = 0; i < count; i++) {
    std::uint32_t v;
    std::memcpy(&v, bytes.data() + i * 4, 4);
    out.push_back(static_cast<std::uint16_t>(v));
  }
  return out;
}
inline std::uint32_t backend_load_vertex_buffer_element(
    std::span<const std::uint8_t> bytes, bool dynamic) {
  const auto indices = to_u16_indices(bytes);
  const std::uint32_t id = raylib::rlLoadVertexBufferElement(
      indices.data(), static_cast<int>(indices.size() * sizeof(std::uint16_t)),
      dynamic);
  if (id)
    element_buffers().insert(id);
  return id;
}
inline void backend_update_vertex_buffer(std::uint32_t id,
                                         std::span<const std::uint8_t> bytes,
                                         std::size_t offset) {
  if (element_buffers().contains(id)) {
    const auto indices = to_u16_indices(bytes);
    raylib::rlUpdateVertexBuffer(
        id, indices.data(),
        static_cast<int>(indices.size() * sizeof(std::uint16_t)),
        static_cast<int>(offset / 2));
    return;
  }
  raylib::rlUpdateVertexBuffer(id, bytes.data(),
                               static_cast<int>(bytes.size()),
                               static_cast<int>(offset));
}
inline void backend_unload_vertex_buffer(std::uint32_t id) {
  if (id)
    raylib::rlUnloadVertexBuffer(id);
  element_buffers().erase(id);
}
inline std::uint32_t backend_load_vertex_array() {
  return raylib::rlLoadVertexArray();
}
inline void backend_unload_vertex_array(std::uint32_t id) {
  if (id)
    raylib::rlUnloadVertexArray(id);
}
inline std::uint32_t &active_vertex_array_id() {
  static std::uint32_t id = 0;
  return id;
}
inline void backend_enable_vertex_array(std::uint32_t id) {
  active_vertex_array_id() = id;
  raylib::rlEnableVertexArray(id);
  // rlgl's VAO enable flushes the batch and drops the FBO binding;
  // restore the framebuffer the caller enabled.
  if (active_framebuffer_id() != 0)
    raylib::rlEnableFramebuffer(active_framebuffer_id());
}
inline void backend_disable_vertex_array() {
  active_vertex_array_id() = 0;
  raylib::rlDisableVertexArray();
}
inline void backend_enable_vertex_buffer(std::uint32_t id) {
  raylib::rlEnableVertexBuffer(id);
}
inline void backend_disable_vertex_buffer() {
  raylib::rlDisableVertexBuffer();
}
inline void backend_enable_vertex_buffer_element(std::uint32_t id) {
  raylib::rlEnableVertexBufferElement(id);
}
inline void backend_disable_vertex_buffer_element() {
  raylib::rlDisableVertexBufferElement();
}
inline void backend_set_vertex_attribute(int index, int components, int type,
                                         bool normalized, int stride,
                                         int offset) {
  const int gl_type = type == 0   ? RL_FLOAT
                      : type == 1 ? RL_UNSIGNED_BYTE
                      : type == 2 ? 0x1404 // GL_INT
                                  : 0x1405; // GL_UNSIGNED_INT
  raylib::rlSetVertexAttribute(static_cast<unsigned int>(index), components,
                               gl_type, normalized, stride, offset);
  raylib::rlEnableVertexAttribute(static_cast<unsigned int>(index));
}
inline void backend_set_vertex_attribute_divisor(int index, int divisor) {
  raylib::rlSetVertexAttributeDivisor(static_cast<unsigned int>(index),
                                      divisor);
}
inline void backend_enable_vertex_attribute(int index) {
  raylib::rlEnableVertexAttribute(static_cast<unsigned int>(index));
}
inline void backend_disable_vertex_attribute(int index) {
  raylib::rlDisableVertexAttribute(static_cast<unsigned int>(index));
}
inline void backend_draw_vertex_array_instanced(int count, int instances) {
  capture::record("vao_draw", RectangleType{0, 0, 0, 0},
                  Color{255, 255, 255, 255}, "");
  // Direct VAO draws bypass the render batch's default-texture bind.
  prepare_vao_draw();
  raylib::rlDrawVertexArrayInstanced(0, count, instances);
}
inline void backend_draw_vertex_array_elements_instanced(int count,
                                                         int instances) {
  capture::record("vao_draw", RectangleType{0, 0, 0, 0},
                  Color{255, 255, 255, 255}, "");
  prepare_vao_draw();
  raylib::rlDrawVertexArrayElementsInstanced(0, count, nullptr, instances);
}
inline void backend_set_uniform(int loc, const void *value, int type,
                                int count) {
  raylib::rlSetUniform(loc, value, type, count);
}
inline void backend_set_uniform_matrix(int loc, MatrixType m) {
  raylib::rlSetUniformMatrix(loc, m);
}
inline std::unordered_map<std::uint32_t, std::pair<int, int>> &fb_sizes() {
  static std::unordered_map<std::uint32_t, std::pair<int, int>> sizes;
  return sizes;
}
inline std::uint32_t backend_load_framebuffer() {
  return raylib::rlLoadFramebuffer();
}
inline void backend_unload_framebuffer(std::uint32_t id) {
  if (id)
    raylib::rlUnloadFramebuffer(id);
}
inline void backend_framebuffer_attach(std::uint32_t fb, TextureType texture,
                                       int attach_type, int level) {
  const int attach =
      attach_type == 0 ? raylib::RL_ATTACHMENT_COLOR_CHANNEL0
      : attach_type == 1 ? raylib::RL_ATTACHMENT_DEPTH
                         : raylib::RL_ATTACHMENT_STENCIL;
  raylib::rlFramebufferAttach(fb, texture.id, attach,
                              raylib::RL_ATTACHMENT_TEXTURE2D, level);
  if (attach_type == 0)
    fb_sizes()[fb] = {texture.width, texture.height};
}
inline bool backend_framebuffer_complete(std::uint32_t fb) {
  return raylib::rlFramebufferComplete(fb);
}
inline void backend_enable_framebuffer(std::uint32_t fb) {
  active_framebuffer_id() = fb;
  raylib::rlEnableFramebuffer(fb);
}
inline void backend_disable_framebuffer() {
  active_framebuffer_id() = 0;
  raylib::rlDisableFramebuffer();
}
inline std::uint32_t backend_get_active_framebuffer() {
  return raylib::rlGetActiveFramebuffer();
}
inline int backend_get_framebuffer_width() {
  const std::uint32_t active = raylib::rlGetActiveFramebuffer();
  auto it = fb_sizes().find(active);
  return it != fb_sizes().end() ? it->second.first
                                : raylib::rlGetFramebufferWidth();
}
inline int backend_get_framebuffer_height() {
  const std::uint32_t active = raylib::rlGetActiveFramebuffer();
  auto it = fb_sizes().find(active);
  return it != fb_sizes().end() ? it->second.second
                                : raylib::rlGetFramebufferHeight();
}
inline TextureType backend_load_texture_depth(int w, int h,
                                              bool render_buffer) {
  TextureType tex{};
  tex.id = raylib::rlLoadTextureDepth(w, h, render_buffer);
  tex.width = w;
  tex.height = h;
  tex.mipmaps = 1;
  return tex;
}
inline std::unordered_map<std::uint32_t, std::unique_ptr<raylib::rlRenderBatch>> &
render_batches() {
  static std::unordered_map<std::uint32_t, std::unique_ptr<raylib::rlRenderBatch>> batches;
  return batches;
}
inline std::uint32_t backend_load_render_batch(int num_buffers,
                                               int buffer_elements) {
  static std::uint32_t next_id = 1;
  const std::uint32_t id = next_id++;
  render_batches()[id] = std::make_unique<raylib::rlRenderBatch>(
      raylib::rlLoadRenderBatch(num_buffers, buffer_elements));
  return id;
}
inline void backend_unload_render_batch(std::uint32_t id) {
  auto it = render_batches().find(id);
  if (it != render_batches().end()) {
    raylib::rlUnloadRenderBatch(*it->second);
    render_batches().erase(it);
  }
}
inline void backend_set_render_batch_active(std::uint32_t id) {
  auto it = render_batches().find(id);
  raylib::rlSetRenderBatchActive(
      it == render_batches().end() ? nullptr : it->second.get());
}
inline std::uint32_t backend_get_texture_id_default() {
  return raylib::rlGetTextureIdDefault();
}
inline std::uint32_t backend_get_shader_id_default() {
  return raylib::rlGetShaderIdDefault();
}

inline ShaderLocs backend_get_shader_locs_default() {
  const int *locs = raylib::rlGetShaderLocsDefault();
  ShaderLocs out;
  out.vertex_position = locs[raylib::RL_SHADER_LOC_VERTEX_POSITION];
  out.vertex_texcoord01 = locs[raylib::RL_SHADER_LOC_VERTEX_TEXCOORD01];
  out.vertex_texcoord02 = locs[raylib::RL_SHADER_LOC_VERTEX_TEXCOORD02];
  out.vertex_normal = locs[raylib::RL_SHADER_LOC_VERTEX_NORMAL];
  out.vertex_tangent = locs[raylib::RL_SHADER_LOC_VERTEX_TANGENT];
  out.vertex_color = locs[raylib::RL_SHADER_LOC_VERTEX_COLOR];
  out.matrix_mvp = locs[raylib::RL_SHADER_LOC_MATRIX_MVP];
  out.matrix_view = locs[raylib::RL_SHADER_LOC_MATRIX_VIEW];
  out.matrix_projection = locs[raylib::RL_SHADER_LOC_MATRIX_PROJECTION];
  out.matrix_model = locs[raylib::RL_SHADER_LOC_MATRIX_MODEL];
  out.matrix_normal = locs[raylib::RL_SHADER_LOC_MATRIX_NORMAL];
  out.vector_view = locs[raylib::RL_SHADER_LOC_VECTOR_VIEW];
  out.color_diffuse = locs[raylib::RL_SHADER_LOC_COLOR_DIFFUSE];
  out.color_specular = locs[raylib::RL_SHADER_LOC_COLOR_SPECULAR];
  out.color_ambient = locs[raylib::RL_SHADER_LOC_COLOR_AMBIENT];
  out.map_albedo = locs[raylib::RL_SHADER_LOC_MAP_ALBEDO];
  out.map_metalness = locs[raylib::RL_SHADER_LOC_MAP_METALNESS];
  out.map_normal = locs[raylib::RL_SHADER_LOC_MAP_NORMAL];
  out.map_roughness = locs[raylib::RL_SHADER_LOC_MAP_ROUGHNESS];
  out.map_occlusion = locs[raylib::RL_SHADER_LOC_MAP_OCCLUSION];
  out.map_emission = locs[raylib::RL_SHADER_LOC_MAP_EMISSION];
  out.map_height = locs[raylib::RL_SHADER_LOC_MAP_HEIGHT];
  out.map_cubemap = locs[raylib::RL_SHADER_LOC_MAP_CUBEMAP];
  out.map_irradiance = locs[raylib::RL_SHADER_LOC_MAP_IRRADIANCE];
  out.map_prefilter = locs[raylib::RL_SHADER_LOC_MAP_PREFILTER];
  return out;
}
} // namespace detail_lowlevel

} // namespace afterhours
