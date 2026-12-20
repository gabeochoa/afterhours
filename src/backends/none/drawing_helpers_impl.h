#pragma once

// The none backend's drawing bodies: recording, and the stubs that say so
// out loud. Declared in draw_api.h; see docs/compiled_mode.md.

#include "drawing_helpers.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

#include "../../low_level_state.h"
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


AH_DEF void draw_text_ex(const afterhours::Font, const char *text,
                         const Vector2Type position, const float font_size,
                         const float, const Color color, const float,
                         const float, const float) {
  // Height is the font size, matching raylib, so a geometry assertion reads
  // the same on either backend.
  capture::record("text", RectangleType{position.x, position.y, 0.f, font_size},
                  color, text ? text : "");
}
AH_DEF void draw_text(const char *text, const float x, const float y,
                      const float font_size, const Color color) {
  capture::record("text", RectangleType{x, y, 0.f, font_size}, color,
                  text ? text : "");
}
AH_DEF void draw_rectangle(const RectangleType rect, const Color color) {
  capture::record("rectangle", rect, color);
}
AH_DEF void draw_rectangle_outline(const RectangleType rect,
                                   const Color color) {
  capture::record("rectangle_outline", rect, color);
}
AH_DEF void draw_rectangle_outline(const RectangleType rect, const Color color,
                                   const float) {
  capture::record("rectangle_outline", rect, color);
}
AH_DEF void draw_rectangle_rounded(const RectangleType rect, const float,
                                   const int, const Color color,
                                   const std::bitset<4>) {
  capture::record("rectangle_rounded", rect, color);
}
AH_DEF void draw_rectangle_rounded_rotated(const RectangleType rect, const float,
                                           const int, const Color color,
                                           const std::bitset<4>, const float) {
  capture::record("rectangle_rounded", rect, color);
}
// Every outline goes through here -- borders and the focus ring -- so it has
// to record, not stub, or neither is observable in a test.
AH_DEF void draw_rectangle_rounded_lines(const RectangleType rect, const float,
                                         const int, const Color color,
                                         const std::bitset<4>) {
  capture::record("rectangle_rounded_lines", rect, color);
}
AH_DEF void draw_rectangle_rounded_lines_ex(const RectangleType rect,
                                            const float, const int,
                                            const float, const Color color) {
  capture::record("rectangle_rounded_lines", rect, color);
}
// Recorded like the other UI fills: gradient tests assert on the stops and
// rect the renderers emitted.
AH_DEF void draw_rectangle_gradient_v(const RectangleType rect,
                                      const Color from, const Color to) {
  capture::record_gradient(false, rect, from, to);
}
AH_DEF void draw_rectangle_gradient_h(const RectangleType rect,
                                      const Color from, const Color to) {
  capture::record_gradient(true, rect, from, to);
}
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
AH_DEF void draw_ring_lines(float centerX, float centerY, float,
                            float outerRadius, float, float, int,
                            Color color) {
  capture::record("ring_lines",
                  RectangleType{centerX - outerRadius, centerY - outerRadius,
                                2 * outerRadius, 2 * outerRadius},
                  color, "");
}
AH_DEF void draw_rectangle_pro(const RectangleType rect,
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
AH_DEF void draw_text_pro(const afterhours::Font, const char *text,
                          const Vector2Type position, const Vector2Type,
                          const float, const float font_size, const float,
                          const Color color) {
  capture::record("text", RectangleType{position.x, position.y, 0.f, font_size},
                  color, text ? text : "");
}
// Bookkeeping only, so capture tests can assert transition counts.
AH_DEF void set_blend_mode(blend::Mode mode) {
  if (mode == blend::detail::current_mode())
    return;
  blend::detail::current_mode() = mode;
  blend::detail::transition_count()++;
  capture::record("blend", RectangleType{}, ColorType{});
}

AH_DEF void set_blend_mode_separate(const blend::Separate &separate) {
  if (blend::detail::current_mode() == blend::Mode::CustomSeparate &&
      blend::detail::current_separate() == separate)
    return;
  blend::detail::current_separate() = separate;
  blend::detail::current_mode() = blend::Mode::CustomSeparate;
  blend::detail::transition_count()++;
  capture::record("blend_separate", RectangleType{}, ColorType{});
}


AH_DEF void begin_shader_mode(graphics::ShaderType &) {
  warn_once(0, "@notimplemented begin_shader_mode on the none backend");
}
AH_DEF void end_shader_mode() {
  warn_once(0, "@notimplemented end_shader_mode on the none backend");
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
AH_DEF void draw_line_ex(Vector2Type start, Vector2Type end, float thickness,
                         Color color) {
  // Recorded rather than unimplemented: a dashed polyline is a run of these,
  // and a test asserting on the pattern has nothing else to read.
  capture::record("line", RectangleType{start.x, start.y, end.x - start.x,
                                        end.y - start.y},
                  color, "");
  (void)thickness;
}
AH_DEF void draw_line_strip(Vector2Type *, int, Color) {
  log_error("@notimplemented draw_line_strip");
}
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
  // Strict < matches raylib's CheckCollisionPointLine boundary.
  return nx * nx + ny * ny < threshold * threshold;
}
AH_DEF bool check_collision_recs(RectangleType a, RectangleType b) {
  return (a.x < b.x + b.width) && (a.x + a.width > b.x) &&
         (a.y < b.y + b.height) && (a.y + a.height > b.y);
}
AH_DEF RectangleType get_collision_rec(RectangleType a, RectangleType b) {
  if (!check_collision_recs(a, b))
    return RectangleType{0, 0, 0, 0};
  const float x1 = std::max(a.x, b.x);
  const float y1 = std::max(a.y, b.y);
  const float x2 = std::min(a.x + a.width, b.x + b.width);
  const float y2 = std::min(a.y + a.height, b.y + b.height);
  return RectangleType{x1, y1, x2 - x1, y2 - y1};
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
AH_DEF void draw_circle_lines_v(Vector2Type center, float radius,
                                Color color) {
  capture::record("circle_lines",
                  RectangleType{center.x - radius, center.y - radius,
                                2 * radius, 2 * radius},
                  color, "");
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
// Recorded as the triangle's bounding box: enough for a test to assert a
// callout tail exists and points the right way, without a polygon in DrawCall.
AH_DEF void draw_quad(const Vector2Type (&)[4], Color) {
  warn_once(0, "@notimplemented draw_quad on the none backend");
}
AH_DEF void draw_texture_quad(TextureType, const Vector2Type (&)[4], Color) {
  warn_once(0, "@notimplemented draw_texture_quad on the none backend");
}

AH_DEF void draw_triangle(Vector2Type a, Vector2Type b, Vector2Type c,
                          Color color) {
  const float x0 = std::min({a.x, b.x, c.x}), x1 = std::max({a.x, b.x, c.x});
  const float y0 = std::min({a.y, b.y, c.y}), y1 = std::max({a.y, b.y, c.y});
  capture::record("triangle", RectangleType{x0, y0, x1 - x0, y1 - y0}, color);
}
AH_DEF void draw_triangle_lines(Vector2Type a, Vector2Type b, Vector2Type c,
                                Color color) {
  draw_triangle(a, b, c, color);
}
namespace detail {
// The rounded-gradient tessellation already recorded itself as one
// gradient call, and there is no GPU here to give the triangles to.
AH_DEF void draw_vertex_colored_triangles(const Vector2Type *, const Color *,
                                          size_t) {}
} // namespace detail
AH_DEF void draw_poly(Vector2Type, int, float, float, Color) {
  log_error("@notimplemented draw_poly");
}
AH_DEF void draw_poly_lines(Vector2Type, int, float, float, Color) {
  log_error("@notimplemented draw_poly_lines");
}
AH_DEF void draw_poly_lines_ex(Vector2Type, int, float, float, float, Color) {
  log_error("@notimplemented draw_poly_lines_ex");
}
AH_DEF void set_mouse_cursor(int) {
  warn_once(0, "@notimplemented set_mouse_cursor on the none backend");
}

namespace detail {
AH_DEF afterhours::Font &default_font_override() {
  static afterhours::Font font{};
  return font;
}
} // namespace detail

AH_DEF void set_default_font(afterhours::Font font) {
  detail::default_font_override() = font;
}
AH_DEF void clear_default_font() { detail::default_font_override() = {}; }
AH_DEF afterhours::Font get_default_font() {
  return detail::default_font_override();
}
AH_DEF afterhours::Font get_unset_font() { return get_default_font(); }

AH_DEF graphics::RenderTextureType load_render_texture(int, int) {
  log_error("@notimplemented load_render_texture");
  return {};
}
AH_DEF graphics::RenderTextureType load_render_texture_with_samples(int, int, int) {
  log_error("@notimplemented load_render_texture_with_samples");
  return {};
}
AH_DEF graphics::RenderTextureType load_msaa_render_texture(int, int, int) {
  log_error("@notimplemented load_msaa_render_texture");
  return {};
}

AH_DEF void unload_render_texture(graphics::RenderTextureType &) {
  log_error("@notimplemented unload_render_texture");
}

AH_DEF void begin_texture_mode(graphics::RenderTextureType &) {
  log_error("@notimplemented begin_texture_mode");
}

AH_DEF void end_texture_mode() {
  log_error("@notimplemented end_texture_mode");
}

namespace graphics {
// Headless record-only clear: the none backend has no GPU target, so record
// the clear colour for draw-call assertions (mirrors backend_clear_screen_buffers).
AH_DEF void clear_background(Color c) {
  capture::record("clear", RectangleType{0, 0, 0, 0}, c, "");
}
} // namespace graphics

AH_DEF void copy_screen_to_render_texture(graphics::RenderTextureType &, RectangleType) {
  log_error("@notimplemented copy_screen_to_render_texture");
}

AH_DEF void draw_render_texture(const graphics::RenderTextureType &, float,
                                float, Color) {
  log_error("@notimplemented draw_render_texture");
}

AH_DEF void draw_texture_rec(TextureType, RectangleType, Vector2Type, Color) {
  log_error("@notimplemented draw_texture_rec");
}
AH_DEF void draw_texture_pro(TextureType, RectangleType, RectangleType,
                             Vector2Type, float, Color, int) {
  log_error("@notimplemented draw_texture_pro");
}

AH_DEF bool capture_render_texture(const graphics::RenderTextureType &,
                                   const std::filesystem::path &) {
  log_error("@notimplemented capture_render_texture");
  return false;
}

AH_DEF std::vector<uint8_t>
capture_render_texture_to_memory(const graphics::RenderTextureType &) {
  log_error("@notimplemented capture_render_texture_to_memory");
  return {};
}

AH_DEF std::optional<RGBACapture>
capture_render_texture_rgba(const graphics::RenderTextureType &) {
  warn_once(0, "@notimplemented capture_render_texture_rgba on the none "
               "backend");
  return std::nullopt;
}

AH_DEF std::optional<PNGCapture>
capture_render_texture_png(const graphics::RenderTextureType &) {
  warn_once(0, "@notimplemented capture_render_texture_png on the none "
               "backend");
  return std::nullopt;
}

AH_DEF std::vector<uint8_t> capture_screen_to_memory() {
  log_error("@notimplemented capture_screen_to_memory");
  return {};
}


AH_DEF TextureType load_texture(const char *) {
  log_error("@notimplemented load_texture");
  return TextureType{};
}

// Records draws rather than issuing them; uploads here return empty by design.
AH_DEF bool texture_is_usable() { return false; }

AH_DEF TextureType load_texture_from_rgba(const std::uint8_t *, int, int,
                                          int) {
  log_error("@notimplemented load_texture_from_rgba");
  return TextureType{};
}

AH_DEF bool update_texture_rgba(TextureType, std::span<const uint8_t>,
                                std::optional<RectangleType>) {
  log_error("@notimplemented update_texture_rgba");
  return false;
}

AH_DEF std::optional<RGBACapture>
read_texture_rgba(TextureType, std::optional<RectangleType>,
                  bool) {
  warn_once(0, "@notimplemented read_texture_rgba on the none backend");
  return std::nullopt;
}

AH_DEF void unload_texture(TextureType &) {
  log_error("@notimplemented unload_texture");
}

AH_DEF void gen_texture_mipmaps(TextureType &) {
  log_error("@notimplemented gen_texture_mipmaps");
}

AH_DEF void set_texture_filter(TextureType &, int) {
  log_error("@notimplemented set_texture_filter");
}

AH_DEF void set_texture_wrap(TextureType &, int) {
  warn_once(0, "@notimplemented set_texture_wrap on the none backend");
}

AH_DEF void draw_fps(int, int) {
  warn_once(0, "@notimplemented draw_fps on the none backend");
}

AH_DEF TextureType load_texture_with_color_key(const char *, const Color,
                                               const Color, int) {
  log_error("@notimplemented load_texture_with_color_key");
  return TextureType{};
}


namespace detail_lowlevel {

AH_DEF void backend_matrix_mode(MatrixMode) {}
AH_DEF void backend_push_matrix() {}
AH_DEF void backend_pop_matrix() {}
AH_DEF void backend_load_identity() {}
AH_DEF void backend_load_matrix(MatrixType) {}
AH_DEF void backend_mult_matrix(MatrixType) {}
AH_DEF MatrixType backend_get_matrix_modelview() {
  return state().modelview[state().mv_i];
}
AH_DEF MatrixType backend_get_matrix_projection() {
  return state().projection[state().proj_i];
}
AH_DEF MatrixType backend_get_matrix_transform() {
  return matrix_multiply(state().modelview[state().mv_i],
                         state().projection[state().proj_i]);
}
AH_DEF void backend_set_clip_planes(float, float) {}
AH_DEF void backend_set_clear_color(Color) {}
AH_DEF void backend_clear_screen_buffers(Color color) {
  capture::record("clear", RectangleType{0, 0, 0, 0}, color, "");
}
AH_DEF void backend_begin_draw(DrawMode mode) {
  const auto text = std::to_string(static_cast<int>(mode));
  capture::record("begin_draw", RectangleType{0, 0, 0, 0},
                  Color{255, 255, 255, 255}, text.c_str());
}
AH_DEF void backend_end_draw() {
  capture::record("end_draw", RectangleType{0, 0, 0, 0},
                  Color{255, 255, 255, 255}, "");
}
AH_DEF void backend_vertex3f(float x, float y, float z) {
  capture::record("vertex", RectangleType{x, z, 0, 0},
                  Color{255, 255, 255, 255}, "");
  (void)y;
}
AH_DEF void backend_tex_coord2f(float, float) {}
AH_DEF void backend_color4ub(std::uint8_t, std::uint8_t, std::uint8_t,
                             std::uint8_t) {}
AH_DEF void backend_normal3f(float, float, float) {}
AH_DEF void backend_set_draw_texture(TextureType) {}
AH_DEF void backend_flush_draw_batch() {
  capture::record("flush_batch", RectangleType{0, 0, 0, 0},
                  Color{255, 255, 255, 255}, "");
}
AH_DEF bool backend_check_draw_batch_limit(int vertices) {
  if (state().batch_vertices + vertices <= 65536)
    return false;
  backend_flush_draw_batch();
  state().batch_vertices = 0;
  return true;
}
AH_DEF void backend_set_depth_test(bool) {}
AH_DEF void backend_set_depth_mask(bool) {}
AH_DEF void backend_set_culling(bool) {}
AH_DEF void backend_enable_texture(TextureType) {}
AH_DEF void backend_disable_texture() {}
AH_DEF void backend_active_texture_slot(int) {}
AH_DEF void backend_enable_texture_cubemap(TextureType) {}
AH_DEF void backend_disable_texture_cubemap() {}
AH_DEF void backend_enable_shader(graphics::ShaderType) {}
AH_DEF void backend_disable_shader() {}


struct VaoState {
  std::uint32_t vertex_buffer = 0;
  std::uint32_t element_buffer = 0;
};
AH_DEF std::unordered_map<std::uint32_t, std::vector<std::uint8_t>> &vbo_store() {
  static std::unordered_map<std::uint32_t, std::vector<std::uint8_t>> m;
  return m;
}
AH_DEF std::unordered_map<std::uint32_t, VaoState> &vao_store() {
  static std::unordered_map<std::uint32_t, VaoState> m;
  return m;
}
AH_DEF std::uint32_t &vao_next_id() {
  static std::uint32_t id = 1;
  return id;
}
AH_DEF std::uint32_t &active_vao_id() {
  static std::uint32_t id = 0;
  return id;
}
AH_DEF std::uint32_t &active_fb_id() {
  static std::uint32_t id = 0;
  return id;
}
AH_DEF std::uint32_t backend_load_vertex_buffer(
    std::span<const std::uint8_t> bytes, bool) {
  const std::uint32_t id = vao_next_id()++;
  vbo_store()[id].assign(bytes.begin(), bytes.end());
  return id;
}
AH_DEF std::uint32_t backend_load_vertex_buffer_element(
    std::span<const std::uint8_t> bytes, bool dynamic) {
  return backend_load_vertex_buffer(bytes, dynamic);
}
AH_DEF void backend_update_vertex_buffer(std::uint32_t id,
                                         std::span<const std::uint8_t> bytes,
                                         std::size_t offset) {
  auto &cpu = vbo_store()[id];
  if (offset + bytes.size() > cpu.size())
    cpu.resize(offset + bytes.size());
  std::copy(bytes.begin(), bytes.end(),
            cpu.begin() + static_cast<std::ptrdiff_t>(offset));
}
AH_DEF void backend_unload_vertex_buffer(std::uint32_t id) {
  vbo_store().erase(id);
}
AH_DEF std::uint32_t backend_load_vertex_array() {
  const std::uint32_t id = vao_next_id()++;
  vao_store()[id] = VaoState{};
  return id;
}
AH_DEF void backend_unload_vertex_array(std::uint32_t id) {
  vao_store().erase(id);
}
AH_DEF void backend_enable_vertex_array(std::uint32_t id) {
  active_vao_id() = id;
}
AH_DEF void backend_disable_vertex_array() { active_vao_id() = 0; }
AH_DEF void backend_enable_vertex_buffer(std::uint32_t id) {
  if (auto it = vao_store().find(active_vao_id()); it != vao_store().end())
    it->second.vertex_buffer = id;
}
AH_DEF void backend_disable_vertex_buffer() {
  if (auto it = vao_store().find(active_vao_id()); it != vao_store().end())
    it->second.vertex_buffer = 0;
}
AH_DEF void backend_enable_vertex_buffer_element(std::uint32_t id) {
  if (auto it = vao_store().find(active_vao_id()); it != vao_store().end())
    it->second.element_buffer = id;
}
AH_DEF void backend_disable_vertex_buffer_element() {
  if (auto it = vao_store().find(active_vao_id()); it != vao_store().end())
    it->second.element_buffer = 0;
}
AH_DEF void backend_set_vertex_attribute(int, int, int, bool, int, int) {}
AH_DEF void backend_enable_vertex_attribute(int) {}
AH_DEF void backend_disable_vertex_attribute(int) {}
AH_DEF void backend_set_vertex_attribute_divisor(int, int) {}
AH_DEF void backend_draw_vertex_array_instanced(int count, int instances) {
  const auto text = std::to_string(count) + "x" + std::to_string(instances);
  capture::record("vao_draw", RectangleType{0, 0, 0, 0},
                  Color{255, 255, 255, 255}, text.c_str());
}
AH_DEF void backend_draw_vertex_array_elements_instanced(int count,
                                                         int instances) {
  backend_draw_vertex_array_instanced(count, instances);
}
AH_DEF void backend_set_uniform(int, const void *, int, int) {}
AH_DEF void backend_set_uniform_matrix(int, MatrixType) {}
AH_DEF std::uint32_t backend_load_framebuffer() { return vao_next_id()++; }
AH_DEF void backend_unload_framebuffer(std::uint32_t) {}
AH_DEF void backend_framebuffer_attach(std::uint32_t, TextureType, int, int) {}
AH_DEF bool backend_framebuffer_complete(std::uint32_t) { return true; }
AH_DEF void backend_enable_framebuffer(std::uint32_t fb) {
  active_fb_id() = fb;
}
AH_DEF void backend_disable_framebuffer() { active_fb_id() = 0; }
AH_DEF std::uint32_t backend_get_active_framebuffer() { return active_fb_id(); }
AH_DEF int backend_get_framebuffer_width() { return 0; }
AH_DEF int backend_get_framebuffer_height() { return 0; }
AH_DEF TextureType backend_load_texture_depth(int w, int h, bool) {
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
AH_DEF std::uint32_t backend_load_render_batch(int, int) { return 1; }
AH_DEF void backend_unload_render_batch(std::uint32_t) {}
AH_DEF void backend_set_render_batch_active(std::uint32_t) {}
AH_DEF std::uint32_t backend_get_texture_id_default() { return 0; }
AH_DEF std::uint32_t backend_get_shader_id_default() { return 0; }

AH_DEF ShaderLocs backend_get_shader_locs_default() { return ShaderLocs{}; }
} // namespace detail_lowlevel

} // namespace afterhours
