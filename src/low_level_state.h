#pragma once

// Shared low-level draw state + backend declarations. Included by
// low_level_draw.h and the backend drawing_helpers.h files so backend
// implementations compile regardless of include order.

#include <cstdint>

#include "developer.h"
#include "graphics_common.h"
#include "plugins/color.h"
#include "plugins/math3d.h"

namespace afterhours {

// Default shader locations in rlgl RL_SHADER_LOC_* order.
struct ShaderLocs {
  int vertex_position = 0;
  int vertex_texcoord01 = 1;
  int vertex_texcoord02 = 2;
  int vertex_normal = 3;
  int vertex_tangent = 4;
  int vertex_color = 5;
  int matrix_mvp = 6;
  int matrix_view = 7;
  int matrix_projection = 8;
  int matrix_model = 9;
  int matrix_normal = 10;
  int vector_view = 11;
  int color_diffuse = 12;
  int color_specular = 13;
  int color_ambient = 14;
  int map_albedo = 15;
  int map_metalness = 16;
  int map_normal = 17;
  int map_roughness = 18;
  int map_occlusion = 19;
  int map_emission = 20;
  int map_height = 21;
  int map_cubemap = 22;
  int map_irradiance = 23;
  int map_prefilter = 24;
};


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
bool backend_clear_depth();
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
std::uint32_t &active_vertex_array_id();
std::uint32_t backend_load_vertex_buffer(std::span<const std::uint8_t> bytes,
                                         bool dynamic);
std::uint32_t backend_load_vertex_buffer_element(
    std::span<const std::uint8_t> bytes, bool dynamic);
void backend_update_vertex_buffer(std::uint32_t id,
                                  std::span<const std::uint8_t> bytes,
                                  std::size_t offset);
void backend_unload_vertex_buffer(std::uint32_t id);
std::uint32_t backend_load_vertex_array();
void backend_unload_vertex_array(std::uint32_t id);
void backend_enable_vertex_array(std::uint32_t id);
void backend_disable_vertex_array();
void backend_enable_vertex_buffer(std::uint32_t id);
void backend_disable_vertex_buffer();
void backend_enable_vertex_buffer_element(std::uint32_t id);
void backend_disable_vertex_buffer_element();
void backend_set_vertex_attribute(int index, int components, int type,
                                  bool normalized, int stride, int offset);
void backend_set_vertex_attribute_divisor(int index, int divisor);
void backend_enable_vertex_attribute(int index);
void backend_disable_vertex_attribute(int index);
void backend_draw_vertex_array_instanced(int count, int instances);
void backend_draw_vertex_array_elements_instanced(int count, int instances);
void backend_set_uniform(int loc, const void *value, int type, int count);
void backend_set_uniform_matrix(int loc, MatrixType m);
std::uint32_t backend_load_framebuffer();
void backend_unload_framebuffer(std::uint32_t id);
void backend_framebuffer_attach(std::uint32_t fb, TextureType texture,
                                int attach_type, int level);
bool backend_framebuffer_complete(std::uint32_t fb);
void backend_enable_framebuffer(std::uint32_t fb);
void backend_disable_framebuffer();
std::uint32_t backend_get_active_framebuffer();
int backend_get_framebuffer_width();
int backend_get_framebuffer_height();
TextureType backend_load_texture_depth(int w, int h, bool render_buffer);
std::uint32_t backend_load_render_batch(int num_buffers, int buffer_elements);
void backend_unload_render_batch(std::uint32_t id);
void backend_set_render_batch_active(std::uint32_t id);
std::uint32_t backend_get_texture_id_default();
std::uint32_t backend_get_shader_id_default();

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
