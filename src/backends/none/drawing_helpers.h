
#pragma once
#include "../../render_capture.h"
#include "../../draw_transform.h"
#include "../../rounded_rect.h"

#include "../../blend.h"
#include "../../texture_sampling.h"

#include <algorithm>
#include <bitset>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "../../capture.h"
#include "../../low_level_state.h"
#include "../../developer.h"
#include "../../graphics_common.h"
#include "../../plugins/color.h"
#include "../../plugins/texture_manager.h"
#include "font_helper.h"
#include "../../warn_once.h"

namespace afterhours {

// ---------------------------------------------------------------------------
// Draw recording
//
// This backend exists so the library builds and runs with no GPU. Logging an
// error per draw call made it useless for testing the render path, which is a
// large part of why rendering.h had no coverage at all -- the imm test harness
// only ever ran autolayout.
//
// Recording instead costs nothing and lets a test assert on what was drawn
// (which text, which colour, which rect) with no window, no font, no GPU. Only
// the ops the UI render path actually emits are recorded; the rest still log,
// because an unimplemented call reached by accident should still be loud.
//
// Tests are responsible for clearing between frames -- see clear_draw_calls().
// ---------------------------------------------------------------------------
// One buffer for every backend, so a test asks the same question whichever it
// built against. This backend exists to record, so it records unconditionally
// rather than waiting for capture::enable().
using DrawCall = capture::DrawnCall;

inline std::vector<DrawCall> &draw_calls() { return capture::calls(); }

inline void clear_draw_calls() { capture::clear(); }

// Recording is this backend's whole purpose, so it does not wait for a caller
// to switch capture on the way a real backend does.
inline const bool capture_always_on = (capture::enable(), true);

inline void draw_text_ex(const afterhours::Font, const char *text,
                         const Vector2Type position, const float font_size,
                         const float, const Color color, const float = 0.0f,
                         const float = 0.0f, const float = 0.0f) {
  // Height is the font size, matching raylib, so a geometry assertion reads
  // the same on either backend.
  capture::record("text", RectangleType{position.x, position.y, 0.f, font_size},
                  color, text ? text : "");
}
inline void draw_text(const char *text, const float x, const float y,
                      const float font_size, const Color color) {
  capture::record("text", RectangleType{x, y, 0.f, font_size}, color,
                  text ? text : "");
}
inline void draw_rectangle(const RectangleType rect, const Color color) {
  capture::record("rectangle", rect, color);
}
inline void draw_rectangle_outline(const RectangleType rect,
                                   const Color color) {
  capture::record("rectangle_outline", rect, color);
}
inline void draw_rectangle_outline(const RectangleType rect, const Color color,
                                   const float) {
  capture::record("rectangle_outline", rect, color);
}
inline void draw_rectangle_rounded(const RectangleType rect, const float,
                                   const int, const Color color,
                                   const std::bitset<4> = std::bitset<4>().set()) {
  capture::record("rectangle_rounded", rect, color);
}
inline void draw_rectangle_rounded_rotated(const RectangleType rect, const float,
                                           const int, const Color color,
                                           const std::bitset<4> = std::bitset<4>().set(),
                                           const float = 0.f) {
  capture::record("rectangle_rounded", rect, color);
}
// Every outline goes through here -- borders and the focus ring -- so it has
// to record, not stub, or neither is observable in a test.
inline void draw_rectangle_rounded_lines(const RectangleType rect, const float,
                                         const int, const Color color,
                                         const std::bitset<4> = std::bitset<4>().set()) {
  capture::record("rectangle_rounded_lines", rect, color);
}
inline void draw_rectangle_rounded_lines_ex(const RectangleType rect,
                                            const float, const int,
                                            const float, const Color color) {
  capture::record("rectangle_rounded_lines", rect, color);
}
// Recorded like the other UI fills: gradient tests assert on the stops and
// rect the renderers emitted.
inline void draw_rectangle_gradient_v(const RectangleType rect,
                                      const Color from, const Color to) {
  capture::record_gradient(false, rect, from, to);
}
inline void draw_rectangle_gradient_h(const RectangleType rect,
                                      const Color from, const Color to) {
  capture::record_gradient(true, rect, from, to);
}
inline void draw_rectangle_gradient_ex(const RectangleType, const Color,
                                       const Color, const Color, const Color) {
  log_error("@notimplemented draw_rectangle_gradient_ex");
}
inline void draw_circle_gradient(int, int, float, Color, Color) {
  log_error("@notimplemented draw_circle_gradient");
}
inline void draw_texture_npatch(const texture_manager::Texture,
                                const RectangleType, int, int, int, int,
                                const Color) {
  log_error("@notimplemented draw_texture_npatch");
}
inline void draw_ring_segment(float, float, float, float, float, float, int,
                              Color) {
  log_error("@notimplemented draw_ring_segment");
}
inline void draw_ring(float, float, float, float, int, Color) {
  log_error("@notimplemented draw_ring");
}
inline void draw_ring_lines(float centerX, float centerY, float,
                            float outerRadius, float, float, int,
                            Color color) {
  capture::record("ring_lines",
                  RectangleType{centerX - outerRadius, centerY - outerRadius,
                                2 * outerRadius, 2 * outerRadius},
                  color, "");
}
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
}
inline void draw_text_pro(const afterhours::Font, const char *text,
                          const Vector2Type position, const Vector2Type,
                          const float, const float font_size, const float,
                          const Color color) {
  capture::record("text", RectangleType{position.x, position.y, 0.f, font_size},
                  color, text ? text : "");
}
// Bookkeeping only, so capture tests can assert transition counts.
inline void set_blend_mode(blend::Mode mode) {
  if (mode == blend::detail::current_mode())
    return;
  blend::detail::current_mode() = mode;
  blend::detail::transition_count()++;
  capture::record("blend", RectangleType{}, ColorType{});
}

inline void set_blend_mode_separate(const blend::Separate &separate) {
  if (blend::detail::current_mode() == blend::Mode::CustomSeparate &&
      blend::detail::current_separate() == separate)
    return;
  blend::detail::current_separate() = separate;
  blend::detail::current_mode() = blend::Mode::CustomSeparate;
  blend::detail::transition_count()++;
  capture::record("blend_separate", RectangleType{}, ColorType{});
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

inline void begin_shader_mode(graphics::ShaderType &) {
  warn_once(0, "@notimplemented begin_shader_mode on the none backend");
}
inline void end_shader_mode() {
  warn_once(0, "@notimplemented end_shader_mode on the none backend");
}

inline void begin_scissor_mode(int x, int y, int w, int h) {
  draw_transform_detail::scissor() = std::array<int, 4>{x, y, w, h};
  log_error("@notimplemented begin_scissor_mode");
}
inline void end_scissor_mode() {
  draw_transform_detail::scissor().reset();
  log_error("@notimplemented end_scissor_mode");
}
inline void push_draw_transform(float scale, float x, float y) {
  draw_transform_detail::stack().push_back({scale, x, y, true});
}
inline void pop_draw_transform() {
  if (!draw_transform_detail::stack().empty())
    draw_transform_detail::stack().pop_back();
}
// No matrix to put back.
inline void resume_draw_transform() {}
// A texture mode can be left and returned to from anywhere here.
inline bool offscreen_detour_available() { return true; }
inline float current_target_scale() { return 1.f; }

inline void push_rotation(float, float, float) {
  log_error("@notimplemented push_rotation");
}
inline void pop_rotation() { log_error("@notimplemented pop_rotation"); }

namespace detail {
// No matrix to push: recorded draws keep their world coordinates.
inline void push_world_transform(Vector2Type, Vector2Type, float) {}
inline void pop_world_transform() {}
} // namespace detail
// No GPU to transform with, but capture still records where the draw
// landed, so a test can assert on a scaled subtree's box.
inline bool clip_masks_supported() { return false; }

inline void push_transform(const Transform2D &t,
                           std::span<const ClipMask> = {}) { detail_transform::push(t); }
inline void pop_transform() { detail_transform::pop(); }
inline void draw_line(int, int, int, int, Color) {
  log_error("@notimplemented draw_line");
}
inline void draw_line_ex(Vector2Type start, Vector2Type end, float thickness,
                         Color color) {
  // Recorded rather than unimplemented: a dashed polyline is a run of these,
  // and a test asserting on the pattern has nothing else to read.
  capture::record("line", RectangleType{start.x, start.y, end.x - start.x,
                                        end.y - start.y},
                  color, "");
  (void)thickness;
}
inline void draw_line_strip(Vector2Type *, int, Color) {
  log_error("@notimplemented draw_line_strip");
}
inline bool check_collision_point_line(Vector2Type point, Vector2Type p1,
                                       Vector2Type p2, float threshold) {
  const float dx = p2.x - p1.x, dy = p2.y - p1.y;
  const float len_sq = dx * dx + dy * dy;
  float t = len_sq > 0.f
                ? ((point.x - p1.x) * dx + (point.y - p1.y) * dy) / len_sq
                : 0.f;
  t = std::clamp(t, 0.f, 1.f);
  const float nx = p1.x + t * dx - point.x;
  const float ny = p1.y + t * dy - point.y;
  // Strict < matches raylib's CheckCollisionPointLine boundary.
  return nx * nx + ny * ny < threshold * threshold;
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
// Recorded as the circle's bounding box, the way circle_lines already is:
// a chart that marks its points with circles has nothing else for a test to
// read, and logging an error per point made this backend noisy enough
// that nobody would notice a real one.
inline void draw_circle(int center_x, int center_y, float radius, Color color) {
  capture::record("circle",
                  RectangleType{static_cast<float>(center_x) - radius,
                                static_cast<float>(center_y) - radius,
                                2 * radius, 2 * radius},
                  color, "");
}
inline void draw_circle_v(Vector2Type center, float radius, Color color) {
  // Recorded, like circle_lines: a stroked path joins its segments with
  // these, and an error per joint is not a backend answer.
  capture::record("circle",
                  RectangleType{center.x - radius, center.y - radius,
                                2 * radius, 2 * radius},
                  color, "");
}
inline void draw_circle_lines(int, int, float, Color) {
  log_error("@notimplemented draw_circle_lines");
}
inline void draw_circle_lines_v(Vector2Type center, float radius,
                                Color color) {
  capture::record("circle_lines",
                  RectangleType{center.x - radius, center.y - radius,
                                2 * radius, 2 * radius},
                  color, "");
}
inline void draw_circle_sector(Vector2Type, float, float, float, int, Color) {
  log_error("@notimplemented draw_circle_sector");
}
inline void draw_circle_sector_lines(Vector2Type, float, float, float, int,
                                     Color) {
  log_error("@notimplemented draw_circle_sector_lines");
}
inline void draw_ellipse(int, int, float, float, Color) {
  log_error("@notimplemented draw_ellipse");
}
inline void draw_ellipse_lines(int, int, float, float, Color) {
  log_error("@notimplemented draw_ellipse_lines");
}
// Recorded as the triangle's bounding box: enough for a test to assert a
// callout tail exists and points the right way, without a polygon in DrawCall.
inline void draw_quad(const Vector2Type (&)[4], Color) {
  warn_once(0, "@notimplemented draw_quad on the none backend");
}
inline void draw_texture_quad(TextureType, const Vector2Type (&)[4], Color) {
  warn_once(0, "@notimplemented draw_texture_quad on the none backend");
}

inline void draw_triangle(Vector2Type a, Vector2Type b, Vector2Type c,
                          Color color) {
  const float x0 = std::min({a.x, b.x, c.x}), x1 = std::max({a.x, b.x, c.x});
  const float y0 = std::min({a.y, b.y, c.y}), y1 = std::max({a.y, b.y, c.y});
  capture::record("triangle", RectangleType{x0, y0, x1 - x0, y1 - y0}, color);
}
inline void draw_triangle_lines(Vector2Type a, Vector2Type b, Vector2Type c,
                                Color color) {
  draw_triangle(a, b, c, color);
}
namespace detail {
// The rounded-gradient tessellation already recorded itself as one
// gradient call, and there is no GPU here to give the triangles to.
inline void draw_vertex_colored_triangles(const Vector2Type *, const Color *,
                                          size_t) {}
} // namespace detail
inline void draw_poly(Vector2Type, int, float, float, Color) {
  log_error("@notimplemented draw_poly");
}
inline void draw_poly_lines(Vector2Type, int, float, float, Color) {
  log_error("@notimplemented draw_poly_lines");
}
inline void draw_poly_lines_ex(Vector2Type, int, float, float, float, Color) {
  log_error("@notimplemented draw_poly_lines_ex");
}
inline void set_mouse_cursor(int) {
  warn_once(0, "@notimplemented set_mouse_cursor on the none backend");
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

inline graphics::RenderTextureType load_render_texture(int, int) {
  log_error("@notimplemented load_render_texture");
  return {};
}
inline graphics::RenderTextureType load_render_texture_with_samples(int, int, int) {
  log_error("@notimplemented load_render_texture_with_samples");
  return {};
}
inline graphics::RenderTextureType load_msaa_render_texture(int, int, int) {
  log_error("@notimplemented load_msaa_render_texture");
  return {};
}

inline void unload_render_texture(graphics::RenderTextureType &) {
  log_error("@notimplemented unload_render_texture");
}

inline bool begin_texture_mode(graphics::RenderTextureType &) {
  log_error("@notimplemented begin_texture_mode");
  return false;
}

inline void end_texture_mode() {
  log_error("@notimplemented end_texture_mode");
}

namespace graphics {
// Headless record-only clear: the none backend has no GPU target, so record
// the clear colour for draw-call assertions (mirrors backend_clear_screen_buffers).
inline void clear_background(Color c) {
  capture::record("clear", RectangleType{0, 0, 0, 0}, c, "");
}
} // namespace graphics
inline bool draw_texture_rounded(TextureType, RectangleType, RectangleType,
                                 float, std::bitset<4>, Color, int = 12) {
  log_error("@notimplemented draw_texture_rounded");
  return false;
}
inline bool draw_render_texture_rounded(const graphics::RenderTextureType &,
                                        RectangleType, RectangleType, float,
                                        std::bitset<4>, Color, int = 12) {
  log_error("@notimplemented draw_render_texture_rounded");
  return false;
}

inline bool draw_texture_rounded(TextureType, RectangleType, RectangleType,
                                 CornerShape, Color, int = 12) {
  log_error("@notimplemented draw_texture_rounded");
  return false;
}
inline bool draw_render_texture_rounded(const graphics::RenderTextureType &,
                                        RectangleType, RectangleType,
                                        CornerShape, Color, int = 12) {
  log_error("@notimplemented draw_render_texture_rounded");
  return false;
}

inline bool draw_render_texture_polygon(const graphics::RenderTextureType &,
                                        RectangleType, RectangleType,
                                        const std::vector<Vector2Type> &,
                                        Color) {
  log_error("@notimplemented draw_render_texture_polygon");
  return false;
}
inline bool draw_render_texture_polygon(const graphics::RenderTextureType &,
                                        RectangleType, RectangleType,
                                        const std::vector<Vector2Type> &,
                                        const std::vector<Vector2Type> &,
                                        Vector2Type, Color) {
  log_error("@notimplemented draw_render_texture_polygon");
  return false;
}
inline bool blur_render_texture_region(const graphics::RenderTextureType &,
                                       const graphics::RenderTextureType &,
                                       RectangleType, RectangleType,
                                       Vector2Type, float = 1.f) {
  log_error("@notimplemented blur_render_texture_region");
  return false;
}
inline graphics::RenderTextureType *active_render_texture() { return nullptr; }

// No GPU to compile a program for, so no quad either. Said out loud rather
// than recorded as a draw that happened.
inline bool draw_shader_rect(graphics::ShaderType &, RectangleType, Color) {
  log_error("@notimplemented draw_shader_rect");
  return false;
}
inline bool draw_shader_texture(graphics::ShaderType &, TextureType,
                                RectangleType, RectangleType, Color) {
  log_error("@notimplemented draw_shader_texture");
  return false;
}

inline void copy_screen_to_render_texture(graphics::RenderTextureType &, RectangleType) {
  log_error("@notimplemented copy_screen_to_render_texture");
}

inline void draw_render_texture(const graphics::RenderTextureType &, float,
                                float, Color) {
  log_error("@notimplemented draw_render_texture");
}

inline void draw_texture_rec(TextureType, RectangleType, Vector2Type, Color) {
  log_error("@notimplemented draw_texture_rec");
}
inline void draw_texture_pro(TextureType, RectangleType, RectangleType,
                             Vector2Type, float, Color, int = -1) {
  log_error("@notimplemented draw_texture_pro");
}

inline bool capture_render_texture(const graphics::RenderTextureType &,
                                   const std::filesystem::path &) {
  log_error("@notimplemented capture_render_texture");
  return false;
}

inline std::vector<uint8_t>
capture_render_texture_to_memory(const graphics::RenderTextureType &) {
  log_error("@notimplemented capture_render_texture_to_memory");
  return {};
}

inline std::optional<RGBACapture>
capture_render_texture_rgba(const graphics::RenderTextureType &) {
  warn_once(0, "@notimplemented capture_render_texture_rgba on the none "
               "backend");
  return std::nullopt;
}

inline std::optional<PNGCapture>
capture_render_texture_png(const graphics::RenderTextureType &) {
  warn_once(0, "@notimplemented capture_render_texture_png on the none "
               "backend");
  return std::nullopt;
}

inline std::vector<uint8_t> capture_screen_to_memory() {
  log_error("@notimplemented capture_screen_to_memory");
  return {};
}

inline constexpr int TEXTURE_FILTER_POINT = sampling::FILTER_POINT;
inline constexpr int TEXTURE_FILTER_BILINEAR = sampling::FILTER_BILINEAR;
inline constexpr int TEXTURE_FILTER_TRILINEAR = sampling::FILTER_TRILINEAR;
inline constexpr int TEXTURE_WRAP_REPEAT = 0;
inline constexpr int TEXTURE_WRAP_CLAMP = 1;
inline constexpr int TEXTURE_WRAP_MIRROR_REPEAT = 2;

inline TextureType load_texture(const char *) {
  log_error("@notimplemented load_texture");
  return TextureType{};
}

// Records draws rather than issuing them; uploads here return empty by design.
inline bool texture_is_usable() { return false; }

inline TextureType load_texture_from_rgba(const std::uint8_t *, int, int,
                                          int = TEXTURE_FILTER_TRILINEAR) {
  log_error("@notimplemented load_texture_from_rgba");
  return TextureType{};
}

inline bool update_texture_rgba(TextureType, std::span<const uint8_t>,
                                std::optional<RectangleType> = std::nullopt) {
  log_error("@notimplemented update_texture_rgba");
  return false;
}

inline std::optional<RGBACapture>
read_texture_rgba(TextureType, std::optional<RectangleType> = std::nullopt,
                  bool = false) {
  warn_once(0, "@notimplemented read_texture_rgba on the none backend");
  return std::nullopt;
}

inline void unload_texture(TextureType &) {
  log_error("@notimplemented unload_texture");
}

inline void gen_texture_mipmaps(TextureType &) {
  log_error("@notimplemented gen_texture_mipmaps");
}

inline void set_texture_filter(TextureType &, int) {
  log_error("@notimplemented set_texture_filter");
}

// No GPU, so no sampler to put this on. It says so rather than accepting the
// call, and the getters answer with what a texture here really carries.
inline void set_texture_anisotropy(TextureType &, int) {
  warn_once(0, "@notimplemented set_texture_anisotropy on the none backend");
}
inline int texture_anisotropy(const TextureType &) { return 1; }
inline int texture_filter(const TextureType &) { return TEXTURE_FILTER_POINT; }

inline void set_texture_wrap(TextureType &, int) {
  warn_once(0, "@notimplemented set_texture_wrap on the none backend");
}

inline void draw_fps(int, int) {
  warn_once(0, "@notimplemented draw_fps on the none backend");
}

inline TextureType load_texture(const char *path, TextureOptions) {
  return load_texture(path);
}
inline TextureType load_texture_from_rgba(const std::uint8_t *rgba, int w,
                                          int h, TextureOptions options) {
  return load_texture_from_rgba(rgba, w, h, static_cast<int>(options.filter));
}
inline TextureOptions texture_options(const TextureType &) {
  return TextureOptions{false, TextureFilter::Bilinear, TextureWrap::Clamp};
}
inline int texture_mip_levels(const TextureType &) { return 1; }
inline std::uint64_t texture_mip_texels_built() { return 0; }

inline TextureType load_texture_with_color_key(const char *, const Color,
                                               const Color, int) {
  log_error("@notimplemented load_texture_with_color_key");
  return TextureType{};
}

inline void begin_blend_mode(blend::Mode mode) { set_blend_mode(mode); }
inline void end_blend_mode() { set_blend_mode(blend::Mode::Alpha); }


namespace detail_lowlevel {

inline void backend_matrix_mode(MatrixMode) {}
inline void backend_push_matrix() {}
inline void backend_pop_matrix() {}
inline void backend_load_identity() {}
inline void backend_load_matrix(MatrixType) {}
inline void backend_mult_matrix(MatrixType) {}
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
  capture::record("clear", RectangleType{0, 0, 0, 0}, color, "");
}
inline bool backend_clear_depth() {
  // Nothing rasterises here, so the record is the whole behaviour and a
  // test can assert the pass happened in the right order.
  capture::record("clear_depth", RectangleType{0, 0, 0, 0},
                  Color{255, 255, 255, 255}, "");
  return true;
}
inline void backend_begin_draw(DrawMode mode) {
  const auto text = std::to_string(static_cast<int>(mode));
  capture::record("begin_draw", RectangleType{0, 0, 0, 0},
                  Color{255, 255, 255, 255}, text.c_str());
}
inline void backend_end_draw() {
  capture::record("end_draw", RectangleType{0, 0, 0, 0},
                  Color{255, 255, 255, 255}, "");
}
inline void backend_vertex3f(float x, float y, float z) {
  capture::record("vertex", RectangleType{x, z, 0, 0},
                  Color{255, 255, 255, 255}, "");
  (void)y;
}
inline void backend_tex_coord2f(float u, float v) {
  // The UV is the part of a textured draw a record-only backend can
  // still tell the truth about, tiling included.
  capture::record("tex_coord", RectangleType{u, v, 0, 0},
                  Color{255, 255, 255, 255}, "");
}
inline void backend_color4ub(std::uint8_t, std::uint8_t, std::uint8_t,
                             std::uint8_t) {}
inline void backend_normal3f(float, float, float) {}
inline void backend_set_draw_texture(TextureType) {}
inline void backend_flush_draw_batch() {
  capture::record("flush_batch", RectangleType{0, 0, 0, 0},
                  Color{255, 255, 255, 255}, "");
}
inline bool backend_check_draw_batch_limit(int vertices) {
  if (state().batch_vertices + vertices <= 65536)
    return false;
  backend_flush_draw_batch();
  state().batch_vertices = 0;
  return true;
}
inline void backend_set_depth_test(bool) {}
inline void backend_set_depth_mask(bool) {}
inline void backend_set_culling(bool) {}
inline void backend_enable_texture(TextureType) {}
inline void backend_disable_texture() {}
inline void backend_active_texture_slot(int) {}
inline void backend_enable_texture_cubemap(TextureType) {}
inline void backend_disable_texture_cubemap() {}
inline void backend_enable_shader(graphics::ShaderType) {}
inline void backend_disable_shader() {}


struct VaoState {
  std::uint32_t vertex_buffer = 0;
  std::uint32_t element_buffer = 0;
};
inline std::unordered_map<std::uint32_t, std::vector<std::uint8_t>> &vbo_store() {
  static std::unordered_map<std::uint32_t, std::vector<std::uint8_t>> m;
  return m;
}
inline std::unordered_map<std::uint32_t, VaoState> &vao_store() {
  static std::unordered_map<std::uint32_t, VaoState> m;
  return m;
}
inline std::uint32_t &vao_next_id() {
  static std::uint32_t id = 1;
  return id;
}
inline std::uint32_t &active_vao_id() {
  static std::uint32_t id = 0;
  return id;
}
inline std::uint32_t &active_fb_id() {
  static std::uint32_t id = 0;
  return id;
}
inline std::uint32_t backend_load_vertex_buffer(
    std::span<const std::uint8_t> bytes, bool) {
  const std::uint32_t id = vao_next_id()++;
  vbo_store()[id].assign(bytes.begin(), bytes.end());
  return id;
}
inline std::uint32_t backend_load_vertex_buffer_element(
    std::span<const std::uint8_t> bytes, bool dynamic) {
  return backend_load_vertex_buffer(bytes, dynamic);
}
inline void backend_update_vertex_buffer(std::uint32_t id,
                                         std::span<const std::uint8_t> bytes,
                                         std::size_t offset) {
  auto &cpu = vbo_store()[id];
  if (offset + bytes.size() > cpu.size())
    cpu.resize(offset + bytes.size());
  std::copy(bytes.begin(), bytes.end(),
            cpu.begin() + static_cast<std::ptrdiff_t>(offset));
}
inline void backend_unload_vertex_buffer(std::uint32_t id) {
  vbo_store().erase(id);
}
inline std::uint32_t backend_load_vertex_array() {
  const std::uint32_t id = vao_next_id()++;
  vao_store()[id] = VaoState{};
  return id;
}
inline void backend_unload_vertex_array(std::uint32_t id) {
  vao_store().erase(id);
}
inline void backend_enable_vertex_array(std::uint32_t id) {
  active_vao_id() = id;
}
inline void backend_disable_vertex_array() { active_vao_id() = 0; }
inline void backend_enable_vertex_buffer(std::uint32_t id) {
  if (auto it = vao_store().find(active_vao_id()); it != vao_store().end())
    it->second.vertex_buffer = id;
}
inline void backend_disable_vertex_buffer() {
  if (auto it = vao_store().find(active_vao_id()); it != vao_store().end())
    it->second.vertex_buffer = 0;
}
inline void backend_enable_vertex_buffer_element(std::uint32_t id) {
  if (auto it = vao_store().find(active_vao_id()); it != vao_store().end())
    it->second.element_buffer = id;
}
inline void backend_disable_vertex_buffer_element() {
  if (auto it = vao_store().find(active_vao_id()); it != vao_store().end())
    it->second.element_buffer = 0;
}
inline void backend_set_vertex_attribute(int, int, int, bool, int, int) {}
inline void backend_enable_vertex_attribute(int) {}
inline void backend_disable_vertex_attribute(int) {}
inline void backend_set_vertex_attribute_divisor(int, int) {}
inline void backend_draw_vertex_array_instanced(int count, int instances) {
  const auto text = std::to_string(count) + "x" + std::to_string(instances);
  capture::record("vao_draw", RectangleType{0, 0, 0, 0},
                  Color{255, 255, 255, 255}, text.c_str());
}
inline void backend_draw_vertex_array_elements_instanced(int count,
                                                         int instances) {
  backend_draw_vertex_array_instanced(count, instances);
}
inline void backend_set_uniform(int, const void *, int, int) {}
inline void backend_set_uniform_matrix(int, MatrixType) {}
inline std::uint32_t backend_load_framebuffer() { return vao_next_id()++; }
inline void backend_unload_framebuffer(std::uint32_t) {}
inline void backend_framebuffer_attach(std::uint32_t, TextureType, int, int) {}
inline bool backend_framebuffer_complete(std::uint32_t) { return true; }
inline void backend_enable_framebuffer(std::uint32_t fb) {
  active_fb_id() = fb;
}
inline void backend_disable_framebuffer() { active_fb_id() = 0; }
inline std::uint32_t backend_get_active_framebuffer() { return active_fb_id(); }
inline int backend_get_framebuffer_width() { return 0; }
inline int backend_get_framebuffer_height() { return 0; }
inline TextureType backend_load_texture_depth(int w, int h, bool) {
  TextureType tex{};
  tex.width = static_cast<float>(w);
  tex.height = static_cast<float>(h);
  [](auto &t) {
    if constexpr (requires { t.id = vao_next_id()++; }) {
      t.id = vao_next_id()++;
    }
  }(tex);
  return tex;
}
inline std::uint32_t backend_load_render_batch(int, int) { return 1; }
inline void backend_unload_render_batch(std::uint32_t) {}
inline void backend_set_render_batch_active(std::uint32_t) {}
inline std::uint32_t backend_get_texture_id_default() { return 0; }
inline std::uint32_t backend_get_shader_id_default() { return 0; }

inline ShaderLocs backend_get_shader_locs_default() { return ShaderLocs{}; }
} // namespace detail_lowlevel

} // namespace afterhours
