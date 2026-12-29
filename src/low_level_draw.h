#pragma once

// Low-level draw layer: the platform-agnostic counterpart of raylib's rlgl
// surface that consumers used directly (immediate vertices, matrix stack,
// GL state, batch control). Per-backend implementations live in the
// backend drawing_helpers.h files; matrix/clip/clear state is shadowed
// here so getters answer identically on every backend.

#include <cmath>
#include <format>
#include <cstdint>

#include "capture.h"
#include "developer.h"
#include "plugins/color.h"
#include "low_level_state.h"
#include "plugins/math3d.h"

namespace afterhours {



// --- Vertex buffers / arrays ---

struct VertexBuffer {
  std::uint32_t id = 0;
};
struct VertexArray {
  std::uint32_t id = 0;
};
struct Framebuffer {
  std::uint32_t id = 0;
};
struct RenderBatch {
  std::uint32_t id = 0;
};

// Attribute value types (rlgl RL_FLOAT etc. numbering is backend-local;
// these are the agnostic tags set_vertex_attribute accepts).
enum class VertexAttribType : int {
  Float = 0,
  UnsignedByte = 1,
  Int = 2,
  UnsignedInt = 3,
};

enum class FramebufferAttach : int {
  Color = 0,
  Depth = 1,
  Stencil = 2,
};



namespace detail_lowlevel {
ShaderLocs backend_get_shader_locs_default();
} // namespace detail_lowlevel

inline VertexBuffer load_vertex_buffer(std::span<const std::uint8_t> bytes,
                                       bool dynamic = false) {
  return VertexBuffer{
      detail_lowlevel::backend_load_vertex_buffer(bytes, dynamic)};
}
inline VertexBuffer load_vertex_buffer_element(
    std::span<const std::uint8_t> bytes, bool dynamic = false) {
  return VertexBuffer{
      detail_lowlevel::backend_load_vertex_buffer_element(bytes, dynamic)};
}
inline void update_vertex_buffer(VertexBuffer buffer,
                                 std::span<const std::uint8_t> bytes,
                                 std::size_t offset = 0) {
  detail_lowlevel::backend_update_vertex_buffer(buffer.id, bytes, offset);
}
inline void unload_vertex_buffer(VertexBuffer &buffer) {
  detail_lowlevel::backend_unload_vertex_buffer(buffer.id);
  buffer = {};
}
inline VertexArray load_vertex_array() {
  return VertexArray{detail_lowlevel::backend_load_vertex_array()};
}
inline void unload_vertex_array(VertexArray &vao) {
  detail_lowlevel::backend_unload_vertex_array(vao.id);
  vao = {};
}
inline void enable_vertex_array(VertexArray vao) {
  detail_lowlevel::backend_enable_vertex_array(vao.id);
}
inline void disable_vertex_array() {
  detail_lowlevel::backend_disable_vertex_array();
}
inline void enable_vertex_buffer(VertexBuffer buffer) {
  detail_lowlevel::backend_enable_vertex_buffer(buffer.id);
}
inline void disable_vertex_buffer() {
  detail_lowlevel::backend_disable_vertex_buffer();
}
inline void enable_vertex_buffer_element(VertexBuffer buffer) {
  detail_lowlevel::backend_enable_vertex_buffer_element(buffer.id);
}
inline void disable_vertex_buffer_element() {
  detail_lowlevel::backend_disable_vertex_buffer_element();
}
inline void set_vertex_attribute(int index, int components,
                                 VertexAttribType type, bool normalized,
                                 int stride, int offset) {
  detail_lowlevel::backend_set_vertex_attribute(
      index, components, static_cast<int>(type), normalized, stride, offset);
}
inline void enable_vertex_attribute(int index) {
  detail_lowlevel::backend_enable_vertex_attribute(index);
}
inline void disable_vertex_attribute(int index) {
  detail_lowlevel::backend_disable_vertex_attribute(index);
}
inline void set_vertex_attribute_divisor(int index, int divisor) {
  detail_lowlevel::backend_set_vertex_attribute_divisor(index, divisor);
}
inline void draw_vertex_array_instanced(int count, int instances) {
  detail_lowlevel::backend_draw_vertex_array_instanced(count, instances);
}
inline void draw_vertex_array_elements_instanced(int count, int instances) {
  detail_lowlevel::backend_draw_vertex_array_elements_instanced(count,
                                                                instances);
}
inline void set_uniform(int loc, const void *value, int type, int count) {
  detail_lowlevel::backend_set_uniform(loc, value, type, count);
}
inline void set_uniform_matrix(int loc, MatrixType m) {
  detail_lowlevel::backend_set_uniform_matrix(loc, m);
}

// --- Framebuffers and render batches ---

inline Framebuffer load_framebuffer() {
  return Framebuffer{detail_lowlevel::backend_load_framebuffer()};
}
inline void unload_framebuffer(Framebuffer &fb) {
  detail_lowlevel::backend_unload_framebuffer(fb.id);
  fb = {};
}
inline void framebuffer_attach(Framebuffer fb, TextureType texture,
                               FramebufferAttach attach_type, int level = 0) {
  detail_lowlevel::backend_framebuffer_attach(
      fb.id, texture, static_cast<int>(attach_type), level);
}
inline bool framebuffer_complete(Framebuffer fb) {
  return detail_lowlevel::backend_framebuffer_complete(fb.id);
}
inline void enable_framebuffer(Framebuffer fb) {
  detail_lowlevel::backend_enable_framebuffer(fb.id);
}
inline void disable_framebuffer() {
  detail_lowlevel::backend_disable_framebuffer();
}
inline std::uint32_t get_active_framebuffer() {
  return detail_lowlevel::backend_get_active_framebuffer();
}
inline int get_framebuffer_width() {
  return detail_lowlevel::backend_get_framebuffer_width();
}
inline int get_framebuffer_height() {
  return detail_lowlevel::backend_get_framebuffer_height();
}
inline TextureType load_texture_depth(int width, int height,
                                      bool render_buffer = false) {
  return detail_lowlevel::backend_load_texture_depth(width, height,
                                                     render_buffer);
}
inline RenderBatch load_render_batch(int num_buffers, int buffer_elements) {
  return RenderBatch{
      detail_lowlevel::backend_load_render_batch(num_buffers, buffer_elements)};
}
inline void unload_render_batch(RenderBatch &batch) {
  detail_lowlevel::backend_unload_render_batch(batch.id);
  batch = {};
}
inline void set_render_batch_active(RenderBatch batch) {
  detail_lowlevel::backend_set_render_batch_active(batch.id);
}
inline std::uint32_t get_texture_id_default() {
  return detail_lowlevel::backend_get_texture_id_default();
}
inline std::uint32_t get_shader_id_default() {
  return detail_lowlevel::backend_get_shader_id_default();
}
inline ShaderLocs get_shader_locs_default() {
  return detail_lowlevel::backend_get_shader_locs_default();
}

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

// Clear depth and keep the colour. Pending immediate vertices go to the
// GPU first, because a batch that lands after the clear would write the
// world's depth straight back in; that's the material-batch flush a
// view-model pass depends on, and doing it here means callers can't forget
// it. Returns whether the backend actually cleared anything: raylib does,
// sokol can't mid-pass and says so instead of pretending. Colours, matrices
// and the active render target all survive.
inline bool clear_depth() { return detail_lowlevel::backend_clear_depth(); }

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

// --- Textured box / quad (mailboy's drawTexBox / drawPlaqueQuad) ---
//
// Shared over the immediate-draw calls above, so raylib and sokol
// rasterize the same geometry and none records it. The current matrix
// stack applies as-is: push_matrix()/translatef()/rotatef() around a
// call moves it, and begin_3d() is the caller's job. Depth testing and
// backface culling are also the caller's state; the faces are wound
// counter-clockwise seen from outside, so either setting paints a
// closed box rather than its far interior.
//
// Tiling past 1 needs a repeating sampler, which lives on the texture:
// call set_texture_wrap(tex, TEXTURE_WRAP_REPEAT) once at load. With
// the default clamp wrap the edge texels stretch, as they would for
// mailboy's carpet at 18x14.

namespace detail_lowlevel {

// One quad into an active Quads batch that already has its texture and
// colour. Corners run around the quad; a takes UV (0,0) -- the top-left
// of the image -- b (0,tile_v), c (tile_u,tile_v), d (tile_u,0).
// Kept as one emitter so a later textured-mesh draw can share the
// bind/emit/restore shape instead of growing a second one; that draw
// itself is a different job (indexed meshes, material ownership).
inline void emit_textured_quad(Vector3Type a, Vector3Type b,
                               Vector3Type c, Vector3Type d, float tile_u,
                               float tile_v) {
  const Vector3Type ab{b.x - a.x, b.y - a.y, b.z - a.z};
  const Vector3Type ad{d.x - a.x, d.y - a.y, d.z - a.z};
  Vector3Type n{ab.y * ad.z - ab.z * ad.y, ab.z * ad.x - ab.x * ad.z,
                ab.x * ad.y - ab.y * ad.x};
  const float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
  if (len > 1e-8f)
    n = {n.x / len, n.y / len, n.z / len};
  normal3f(n.x, n.y, n.z);
  tex_coord2f(0.f, 0.f);
  vertex3f(a.x, a.y, a.z);
  tex_coord2f(0.f, tile_v);
  vertex3f(b.x, b.y, b.z);
  tex_coord2f(tile_u, tile_v);
  vertex3f(c.x, c.y, c.z);
  tex_coord2f(tile_u, 0.f);
  vertex3f(d.x, d.y, d.z);
}


} // namespace detail_lowlevel

// A single textured quad in 3D: a plaque, poster, or label. Corners
// run around the quad, counter-clockwise seen from the side that
// should show the image right-way round, with a at the image's
// top-left. An empty texture draws nothing.
inline void draw_textured_quad_3d(TextureType texture, Vector3Type a,
                                  Vector3Type b, Vector3Type c,
                                  Vector3Type d, Color tint,
                                  float tile_u = 1.f, float tile_v = 1.f) {
  if (texture.width <= 0 || texture.height <= 0)
    return;
  if (capture::enabled()) {
    const std::string tiling = std::format("tile={:g},{:g}", tile_u, tile_v);
    const float x0 = std::min(std::min(a.x, b.x), std::min(c.x, d.x));
    const float x1 = std::max(std::max(a.x, b.x), std::max(c.x, d.x));
    const float z0 = std::min(std::min(a.z, b.z), std::min(c.z, d.z));
    const float z1 = std::max(std::max(a.z, b.z), std::max(c.z, d.z));
    capture::record(
        "textured_quad_3d", RectangleType{x0, z0, x1 - x0, z1 - z0}, tint,
        tiling.c_str());
  }
  set_draw_texture(texture);
  begin_draw(DrawMode::Quads);
  color4ub(tint.r, tint.g, tint.b, tint.a);
  detail_lowlevel::emit_textured_quad(a, b, c, d, tile_u, tile_v);
  end_draw();
  set_draw_texture(TextureType{});
}

// A textured box centred on pos, one texture on all six faces.
// tile_x/y/z repeat the image along each world axis, so a carpet can
// ask for {18, 1, 14} and a wall for {4, 1, 1} without the thin faces
// smearing a differently scaled copy. An empty texture draws nothing;
// callers that want mailboy's flat-colour fallback can draw_cube().
inline void draw_textured_cube(TextureType texture, Vector3Type pos,
                               Vector3Type size, Color tint,
                               float tile_x = 1.f, float tile_y = 1.f,
                               float tile_z = 1.f) {
  if (texture.width <= 0 || texture.height <= 0)
    return;
  if (capture::enabled()) {
    const std::string tiling =
        std::format("tile={:g},{:g},{:g}", tile_x, tile_y, tile_z);
    capture::record(
        "textured_cube",
        RectangleType{pos.x - size.x / 2.f, pos.z - size.z / 2.f, size.x,
                      size.z},
        tint, tiling.c_str());
  }
  const float hx = size.x / 2.f, hy = size.y / 2.f, hz = size.z / 2.f;
  const auto v = [&](float x, float y, float z) {
    return Vector3Type{pos.x + x, pos.y + y, pos.z + z};
  };
  set_draw_texture(texture);
  begin_draw(DrawMode::Quads);
  color4ub(tint.r, tint.g, tint.b, tint.a);
  using detail_lowlevel::emit_textured_quad;
  // Front and back, then top, bottom, right, left (mailboy's order).
  emit_textured_quad(v(-hx, hy, hz), v(-hx, -hy, hz), v(hx, -hy, hz),
                     v(hx, hy, hz), tile_x, tile_y);
  emit_textured_quad(v(hx, hy, -hz), v(hx, -hy, -hz), v(-hx, -hy, -hz),
                     v(-hx, hy, -hz), tile_x, tile_y);
  emit_textured_quad(v(-hx, hy, -hz), v(-hx, hy, hz), v(hx, hy, hz),
                     v(hx, hy, -hz), tile_x, tile_z);
  emit_textured_quad(v(-hx, -hy, hz), v(-hx, -hy, -hz), v(hx, -hy, -hz),
                     v(hx, -hy, hz), tile_x, tile_z);
  emit_textured_quad(v(hx, hy, hz), v(hx, -hy, hz), v(hx, -hy, -hz),
                     v(hx, hy, -hz), tile_z, tile_y);
  emit_textured_quad(v(-hx, hy, -hz), v(-hx, -hy, -hz), v(-hx, -hy, hz),
                     v(-hx, hy, hz), tile_z, tile_y);
  end_draw();
  set_draw_texture(TextureType{});
}

} // namespace afterhours
