#pragma once

// Low-level draw layer: the platform-agnostic counterpart of raylib's rlgl
// surface that consumers used directly (immediate vertices, matrix stack,
// GL state, batch control). Per-backend implementations live in the
// backend drawing_helpers.h files; matrix/clip/clear state is shadowed
// here so getters answer identically on every backend.

#include <cstdint>

#include "capture.h"
#include "developer.h"
#include "plugins/color.h"
#include "plugins/math3d.h"

namespace afterhours {

namespace detail_lowlevel {

void backend_matrix_mode(MatrixMode mode);
void backend_push_matrix();
void backend_pop_matrix();
void backend_load_identity();
void backend_load_matrix(MatrixType m);
void backend_mult_matrix(MatrixType m);
MatrixType backend_get_matrix_modelview();
MatrixType backend_get_matrix_projection();
MatrixType backend_get_matrix_transform();
void backend_set_clip_planes(float near_plane, float far_plane);
void backend_set_clear_color(Color color);
void backend_clear_screen_buffers(Color color);
void backend_begin_draw(DrawMode mode);
void backend_end_draw();
void backend_vertex3f(float x, float y, float z);
void backend_tex_coord2f(float u, float v);
void backend_color4ub(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                      std::uint8_t a);
void backend_normal3f(float x, float y, float z);
void backend_set_draw_texture(TextureType texture);
void backend_flush_draw_batch();
bool backend_check_draw_batch_limit(int vertices);
void backend_set_depth_test(bool enabled);
void backend_set_depth_mask(bool enabled);
void backend_set_culling(bool enabled);
void backend_enable_texture(TextureType texture);
void backend_disable_texture();
void backend_active_texture_slot(int slot);
void backend_enable_texture_cubemap(TextureType texture);
void backend_disable_texture_cubemap();
void backend_enable_shader(graphics::ShaderType shader);
void backend_disable_shader();

struct State {
  MatrixType modelview[32]{};
  MatrixType projection[32]{};
  MatrixType texture[32]{};
  int mv_i = 0, proj_i = 0, tex_i = 0;
  MatrixMode mode = MatrixMode::Modelview;
  float clip_near = 0.01f;
  float clip_far = 1000.f;
  Color clear_color{0, 0, 0, 0};
  int batch_vertices = 0;
  DrawMode active_mode = DrawMode::Triangles;
  bool in_draw = false;
  State() {
    modelview[0] = matrix_identity();
    projection[0] = matrix_identity();
    texture[0] = matrix_identity();
  }
  MatrixType &current() {
    return mode == MatrixMode::Modelview
               ? modelview[mv_i]
               : (mode == MatrixMode::Projection ? projection[proj_i]
                                                 : texture[tex_i]);
  }
};

inline State &state() {
  static State s;
  return s;
}

} // namespace detail_lowlevel

} // namespace afterhours

// Backend implementations (detail_lowlevel::backend_*) live in the
// backend drawing_helpers.h files; include them now that State exists.
#include "drawing_helpers.h"

namespace afterhours {

// --- Matrix stack ---

inline void matrix_mode(MatrixMode mode) {
  detail_lowlevel::state().mode = mode;
  detail_lowlevel::backend_matrix_mode(mode);
}

inline void push_matrix() {
  auto &st = detail_lowlevel::state();
  int &i = st.mode == MatrixMode::Modelview
               ? st.mv_i
               : (st.mode == MatrixMode::Projection ? st.proj_i : st.tex_i);
  if (i < 31) {
    st.current() = st.current();
    i++;
    st.current() =
        (st.mode == MatrixMode::Modelview
             ? st.modelview[i - 1]
             : (st.mode == MatrixMode::Projection ? st.projection[i - 1]
                                                  : st.texture[i - 1]));
  }
  detail_lowlevel::backend_push_matrix();
}

inline void pop_matrix() {
  auto &st = detail_lowlevel::state();
  int &i = st.mode == MatrixMode::Modelview
               ? st.mv_i
               : (st.mode == MatrixMode::Projection ? st.proj_i : st.tex_i);
  if (i > 0)
    i--;
  detail_lowlevel::backend_pop_matrix();
}

inline void load_identity() {
  detail_lowlevel::state().current() = matrix_identity();
  detail_lowlevel::backend_load_identity();
}

inline void load_matrix(MatrixType m) {
  detail_lowlevel::state().current() = m;
  detail_lowlevel::backend_load_matrix(m);
}

inline void mult_matrix(MatrixType m) {
  auto &cur = detail_lowlevel::state().current();
  cur = matrix_multiply(m, cur);
  detail_lowlevel::backend_mult_matrix(m);
}

inline void translatef(float x, float y, float z) {
  mult_matrix(matrix_translate(x, y, z));
}

inline void rotatef(float angle_deg, float x, float y, float z) {
  mult_matrix(matrix_rotate({x, y, z}, angle_deg * DEG2RAD));
}

inline void scalef(float x, float y, float z) {
  mult_matrix(matrix_scale(x, y, z));
}

inline void frustum(float left, float right, float bottom, float top,
                    float near_plane, float far_plane) {
  mult_matrix(matrix_frustum(left, right, bottom, top, near_plane, far_plane));
}

inline void ortho(float left, float right, float bottom, float top,
                  float near_plane, float far_plane) {
  mult_matrix(matrix_ortho(left, right, bottom, top, near_plane, far_plane));
}

inline MatrixType get_matrix_modelview() {
  return detail_lowlevel::backend_get_matrix_modelview();
}
inline MatrixType get_matrix_projection() {
  return detail_lowlevel::backend_get_matrix_projection();
}
inline MatrixType get_matrix_transform() {
  return detail_lowlevel::backend_get_matrix_transform();
}

inline void set_clip_planes(float near_plane, float far_plane) {
  auto &st = detail_lowlevel::state();
  st.clip_near = near_plane;
  st.clip_far = far_plane;
  detail_lowlevel::backend_set_clip_planes(near_plane, far_plane);
}
inline float get_cull_distance_near() {
  return detail_lowlevel::state().clip_near;
}
inline float get_cull_distance_far() {
  return detail_lowlevel::state().clip_far;
}

// --- Clear ---

inline void set_clear_color(Color color) {
  detail_lowlevel::state().clear_color = color;
  detail_lowlevel::backend_set_clear_color(color);
}
inline void clear_screen_buffers() {
  detail_lowlevel::backend_clear_screen_buffers(
      detail_lowlevel::state().clear_color);
}

// --- Immediate draws ---

inline void begin_draw(DrawMode mode) {
  auto &st = detail_lowlevel::state();
  st.active_mode = mode;
  st.in_draw = true;
  detail_lowlevel::backend_begin_draw(mode);
}
inline void end_draw() {
  detail_lowlevel::state().in_draw = false;
  detail_lowlevel::backend_end_draw();
}
inline void vertex2f(float x, float y) {
  detail_lowlevel::state().batch_vertices++;
  detail_lowlevel::backend_vertex3f(x, y, 0.f);
}
inline void vertex2i(int x, int y) { vertex2f(static_cast<float>(x), static_cast<float>(y)); }
inline void vertex3f(float x, float y, float z) {
  detail_lowlevel::state().batch_vertices++;
  detail_lowlevel::backend_vertex3f(x, y, z);
}
inline void tex_coord2f(float u, float v) {
  detail_lowlevel::backend_tex_coord2f(u, v);
}
inline void color4ub(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                     std::uint8_t a) {
  detail_lowlevel::backend_color4ub(r, g, b, a);
}
inline void color4f(float r, float g, float b, float a) {
  detail_lowlevel::backend_color4ub(
      static_cast<std::uint8_t>(std::clamp(r, 0.f, 1.f) * 255.f),
      static_cast<std::uint8_t>(std::clamp(g, 0.f, 1.f) * 255.f),
      static_cast<std::uint8_t>(std::clamp(b, 0.f, 1.f) * 255.f),
      static_cast<std::uint8_t>(std::clamp(a, 0.f, 1.f) * 255.f));
}
inline void normal3f(float x, float y, float z) {
  detail_lowlevel::backend_normal3f(x, y, z);
}
inline void set_draw_texture(TextureType texture) {
  detail_lowlevel::backend_set_draw_texture(texture);
}
inline void flush_draw_batch() {
  detail_lowlevel::backend_flush_draw_batch();
  detail_lowlevel::state().batch_vertices = 0;
}
// Returns true when the batch was flushed to make room.
inline bool check_draw_batch_limit(int vertices) {
  return detail_lowlevel::backend_check_draw_batch_limit(vertices);
}

// --- GL state ---

inline void enable_depth_test() { detail_lowlevel::backend_set_depth_test(true); }
inline void disable_depth_test() { detail_lowlevel::backend_set_depth_test(false); }
inline void enable_depth_mask() { detail_lowlevel::backend_set_depth_mask(true); }
inline void disable_depth_mask() { detail_lowlevel::backend_set_depth_mask(false); }
inline void enable_backface_culling() { detail_lowlevel::backend_set_culling(true); }
inline void disable_backface_culling() { detail_lowlevel::backend_set_culling(false); }
inline void enable_texture(TextureType texture) {
  detail_lowlevel::backend_enable_texture(texture);
}
inline void disable_texture() { detail_lowlevel::backend_disable_texture(); }
inline void active_texture_slot(int slot) {
  detail_lowlevel::backend_active_texture_slot(slot);
}
inline void enable_texture_cubemap(TextureType texture) {
  detail_lowlevel::backend_enable_texture_cubemap(texture);
}
inline void disable_texture_cubemap() {
  detail_lowlevel::backend_disable_texture_cubemap();
}
inline void enable_shader(graphics::ShaderType shader) {
  detail_lowlevel::backend_enable_shader(shader);
}
inline void disable_shader() { detail_lowlevel::backend_disable_shader(); }

} // namespace afterhours
