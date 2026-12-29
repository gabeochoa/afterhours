
#pragma once

#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_map>

#include "../../capture.h"
#include "../../developer.h"
#include "../../graphics.h"
#include "../../low_level_draw.h"
#include "../../plugins/color.h"

namespace afterhours {

namespace detail_3d {
constexpr float PI = afterhours::PI;

inline void set_color(const Color c) { sgl_c4b(c.r, c.g, c.b, c.a); }

// The active pass when there is one. A model in a clip target or a
// capture at another size takes that target's aspect, the way raylib's
// BeginMode3D takes the bound framebuffer's.
inline float screen_w() {
  const auto &pass = graphics::metal_detail::g_active_pass;
  if (pass.valid && pass.logical_w > 0.f)
    return pass.logical_w;
  const float dpi = sapp_dpi_scale();
  const float w = static_cast<float>(sapp_width()) / (dpi > 0 ? dpi : 1.f);
  return w > 0 ? w : static_cast<float>(graphics::get_render_width());
}
inline float screen_h() {
  const auto &pass = graphics::metal_detail::g_active_pass;
  if (pass.valid && pass.logical_h > 0.f)
    return pass.logical_h;
  const float dpi = sapp_dpi_scale();
  const float h = static_cast<float>(sapp_height()) / (dpi > 0 ? dpi : 1.f);
  return h > 0 ? h : static_cast<float>(graphics::get_render_height());
}
} // namespace detail_3d

inline void begin_3d(Camera3D &cam) {
  detail_lowlevel::sync_begin_3d(cam, detail_3d::screen_w() / detail_3d::screen_h());
  sgl_matrix_mode_projection();
  sgl_push_matrix();

  // sokol_gl's ortho/perspective produce OpenGL clip-space Z in [-1,+1],
  // but Metal clips to [0,+1]. Pre-load a fixup matrix so the final
  // projection maps Z into Metal's range: z_metal = 0.5*z_gl + 0.5.
  // clang-format off
  static const float gl_to_metal[16] = {
      1,0,0,0,  0,1,0,0,  0,0,0.5f,0,  0,0,0.5f,1
  };
  // clang-format on
  sgl_load_matrix(gl_to_metal);

  float aspect = detail_3d::screen_w() / detail_3d::screen_h();

  if (cam.projection == 0) {
    sgl_perspective(sgl_rad(cam.fovy), aspect, detail_lowlevel::state().clip_near, detail_lowlevel::state().clip_far);
  } else {
    float top = cam.fovy / 2.0f;
    float right = top * aspect;
    sgl_ortho(-right, right, -top, top, detail_lowlevel::state().clip_near, detail_lowlevel::state().clip_far);
  }

  sgl_matrix_mode_modelview();
  sgl_push_matrix();
  sgl_load_identity();
  sgl_lookat(cam.position.x, cam.position.y, cam.position.z, cam.target.x,
             cam.target.y, cam.target.z, cam.up.x, cam.up.y, cam.up.z);
}

inline void end_3d() {
  detail_lowlevel::sync_end_3d();
  sgl_matrix_mode_modelview();
  sgl_pop_matrix();
  sgl_matrix_mode_projection();
  sgl_pop_matrix();
  sgl_matrix_mode_modelview();
}

inline void draw_cube(Vector3Type pos, float w, float h, float d, Color c) {
  float x0 = pos.x - w / 2, x1 = pos.x + w / 2;
  float y0 = pos.y - h / 2, y1 = pos.y + h / 2;
  float z0 = pos.z - d / 2, z1 = pos.z + d / 2;

  detail_3d::set_color(c);
  sgl_begin_quads();
  // Front
  sgl_v3f(x0, y0, z1);
  sgl_v3f(x1, y0, z1);
  sgl_v3f(x1, y1, z1);
  sgl_v3f(x0, y1, z1);
  // Back
  sgl_v3f(x1, y0, z0);
  sgl_v3f(x0, y0, z0);
  sgl_v3f(x0, y1, z0);
  sgl_v3f(x1, y1, z0);
  // Top
  sgl_v3f(x0, y1, z1);
  sgl_v3f(x1, y1, z1);
  sgl_v3f(x1, y1, z0);
  sgl_v3f(x0, y1, z0);
  // Bottom
  sgl_v3f(x0, y0, z0);
  sgl_v3f(x1, y0, z0);
  sgl_v3f(x1, y0, z1);
  sgl_v3f(x0, y0, z1);
  // Right
  sgl_v3f(x1, y0, z1);
  sgl_v3f(x1, y0, z0);
  sgl_v3f(x1, y1, z0);
  sgl_v3f(x1, y1, z1);
  // Left
  sgl_v3f(x0, y0, z0);
  sgl_v3f(x0, y0, z1);
  sgl_v3f(x0, y1, z1);
  sgl_v3f(x0, y1, z0);
  sgl_end();
}

inline void draw_cube_wires(Vector3Type pos, float w, float h, float d,
                            Color c) {
  float x0 = pos.x - w / 2, x1 = pos.x + w / 2;
  float y0 = pos.y - h / 2, y1 = pos.y + h / 2;
  float z0 = pos.z - d / 2, z1 = pos.z + d / 2;

  detail_3d::set_color(c);
  sgl_begin_lines();
  // Bottom face
  sgl_v3f(x0, y0, z0);
  sgl_v3f(x1, y0, z0);
  sgl_v3f(x1, y0, z0);
  sgl_v3f(x1, y0, z1);
  sgl_v3f(x1, y0, z1);
  sgl_v3f(x0, y0, z1);
  sgl_v3f(x0, y0, z1);
  sgl_v3f(x0, y0, z0);
  // Top face
  sgl_v3f(x0, y1, z0);
  sgl_v3f(x1, y1, z0);
  sgl_v3f(x1, y1, z0);
  sgl_v3f(x1, y1, z1);
  sgl_v3f(x1, y1, z1);
  sgl_v3f(x0, y1, z1);
  sgl_v3f(x0, y1, z1);
  sgl_v3f(x0, y1, z0);
  // Vertical edges
  sgl_v3f(x0, y0, z0);
  sgl_v3f(x0, y1, z0);
  sgl_v3f(x1, y0, z0);
  sgl_v3f(x1, y1, z0);
  sgl_v3f(x1, y0, z1);
  sgl_v3f(x1, y1, z1);
  sgl_v3f(x0, y0, z1);
  sgl_v3f(x0, y1, z1);
  sgl_end();
}

inline void draw_plane(Vector3Type center, Vector2Type size, Color c) {
  float hw = size.x / 2.0f;
  float hd = size.y / 2.0f;

  detail_3d::set_color(c);
  sgl_begin_quads();
  sgl_v3f(center.x - hw, center.y, center.z - hd);
  sgl_v3f(center.x - hw, center.y, center.z + hd);
  sgl_v3f(center.x + hw, center.y, center.z + hd);
  sgl_v3f(center.x + hw, center.y, center.z - hd);
  sgl_end();
}

inline void draw_sphere(Vector3Type pos, float radius, Color c) {
  constexpr int RINGS = 12;
  constexpr int SLICES = 12;

  detail_3d::set_color(c);

  for (int i = 0; i < RINGS; i++) {
    float phi0 = detail_3d::PI * static_cast<float>(i) / RINGS;
    float phi1 = detail_3d::PI * static_cast<float>(i + 1) / RINGS;
    float sp0 = sinf(phi0), cp0 = cosf(phi0);
    float sp1 = sinf(phi1), cp1 = cosf(phi1);

    sgl_begin_triangle_strip();
    for (int j = 0; j <= SLICES; j++) {
      float theta = 2.0f * detail_3d::PI * static_cast<float>(j) / SLICES;
      float st = sinf(theta), ct = cosf(theta);
      sgl_v3f(pos.x + radius * sp0 * ct, pos.y + radius * cp0,
              pos.z + radius * sp0 * st);
      sgl_v3f(pos.x + radius * sp1 * ct, pos.y + radius * cp1,
              pos.z + radius * sp1 * st);
    }
    sgl_end();
  }
}

inline void draw_sphere_wires(Vector3Type pos, float radius, int rings,
                              int slices, Color c) {
  detail_3d::set_color(c);

  for (int i = 1; i < rings; i++) {
    float phi = detail_3d::PI * static_cast<float>(i) / rings;
    float sp = sinf(phi), cp = cosf(phi);
    sgl_begin_line_strip();
    for (int j = 0; j <= slices; j++) {
      float theta = 2.0f * detail_3d::PI * static_cast<float>(j) / slices;
      sgl_v3f(pos.x + radius * sp * cosf(theta), pos.y + radius * cp,
              pos.z + radius * sp * sinf(theta));
    }
    sgl_end();
  }

  for (int j = 0; j < slices; j++) {
    float theta = 2.0f * detail_3d::PI * static_cast<float>(j) / slices;
    float st = sinf(theta), ct = cosf(theta);
    sgl_begin_line_strip();
    for (int i = 0; i <= rings; i++) {
      float phi = detail_3d::PI * static_cast<float>(i) / rings;
      sgl_v3f(pos.x + radius * sinf(phi) * ct, pos.y + radius * cosf(phi),
              pos.z + radius * sinf(phi) * st);
    }
    sgl_end();
  }
}

inline void draw_cylinder(Vector3Type pos, float rtop, float rbot, float h,
                           int slices, Color c) {
  detail_3d::set_color(c);
  float y0 = pos.y;
  float y1 = pos.y + h;

  sgl_begin_triangle_strip();
  for (int i = 0; i <= slices; i++) {
    float a = 2.0f * detail_3d::PI * static_cast<float>(i) / slices;
    float ca = cosf(a), sa = sinf(a);
    sgl_v3f(pos.x + rbot * ca, y0, pos.z + rbot * sa);
    sgl_v3f(pos.x + rtop * ca, y1, pos.z + rtop * sa);
  }
  sgl_end();

  if (rtop > 0.0f) {
    sgl_begin_triangle_strip();
    for (int i = 0; i <= slices; i++) {
      float a = 2.0f * detail_3d::PI * static_cast<float>(i) / slices;
      sgl_v3f(pos.x, y1, pos.z);
      sgl_v3f(pos.x + rtop * cosf(a), y1, pos.z + rtop * sinf(a));
    }
    sgl_end();
  }

  if (rbot > 0.0f) {
    sgl_begin_triangle_strip();
    for (int i = 0; i <= slices; i++) {
      float a = 2.0f * detail_3d::PI * static_cast<float>(i) / slices;
      sgl_v3f(pos.x + rbot * cosf(a), y0, pos.z + rbot * sinf(a));
      sgl_v3f(pos.x, y0, pos.z);
    }
    sgl_end();
  }
}

inline void draw_cylinder_ex(Vector3Type start, Vector3Type end,
                             float start_radius, float end_radius, int sides,
                             Color c) {
  detail_3d::set_color(c);

  float ax = end.x - start.x;
  float ay = end.y - start.y;
  float az = end.z - start.z;
  float axis_len = sqrtf(ax * ax + ay * ay + az * az);
  if (axis_len < 1e-6f || sides < 3) return;
  ax /= axis_len;
  ay /= axis_len;
  az /= axis_len;

  float hx = 0.f;
  float hy = 1.f;
  float hz = 0.f;
  if (fabsf(ay) > 0.9f) {
    hx = 1.f;
    hy = 0.f;
  }
  float ux = hy * az - hz * ay;
  float uy = hz * ax - hx * az;
  float uz = hx * ay - hy * ax;
  float ulen = sqrtf(ux * ux + uy * uy + uz * uz);
  if (ulen < 1e-6f) return;
  ux /= ulen;
  uy /= ulen;
  uz /= ulen;
  float vx = ay * uz - az * uy;
  float vy = az * ux - ax * uz;
  float vz = ax * uy - ay * ux;

  sgl_begin_triangle_strip();
  for (int i = 0; i <= sides; i++) {
    float a = 2.0f * detail_3d::PI * static_cast<float>(i) / sides;
    float ca = cosf(a);
    float sa = sinf(a);
    float ox = ux * ca + vx * sa;
    float oy = uy * ca + vy * sa;
    float oz = uz * ca + vz * sa;
    sgl_v3f(start.x + start_radius * ox, start.y + start_radius * oy,
            start.z + start_radius * oz);
    sgl_v3f(end.x + end_radius * ox, end.y + end_radius * oy,
            end.z + end_radius * oz);
  }
  sgl_end();

  if (end_radius > 0.0f) {
    sgl_begin_triangle_strip();
    for (int i = 0; i <= sides; i++) {
      float a = 2.0f * detail_3d::PI * static_cast<float>(i) / sides;
      float ca = cosf(a);
      float sa = sinf(a);
      sgl_v3f(end.x, end.y, end.z);
      sgl_v3f(end.x + end_radius * (ux * ca + vx * sa),
              end.y + end_radius * (uy * ca + vy * sa),
              end.z + end_radius * (uz * ca + vz * sa));
    }
    sgl_end();
  }

  if (start_radius > 0.0f) {
    sgl_begin_triangle_strip();
    for (int i = 0; i <= sides; i++) {
      float a = 2.0f * detail_3d::PI * static_cast<float>(i) / sides;
      float ca = cosf(a);
      float sa = sinf(a);
      sgl_v3f(start.x + start_radius * (ux * ca + vx * sa),
              start.y + start_radius * (uy * ca + vy * sa),
              start.z + start_radius * (uz * ca + vz * sa));
      sgl_v3f(start.x, start.y, start.z);
    }
    sgl_end();
  }
}

inline void draw_cylinder_wires(Vector3Type start, Vector3Type end, float rtop,
                                float rbot, int slices, Color c) {
  detail_3d::set_color(c);

  sgl_begin_line_strip();
  for (int i = 0; i <= slices; i++) {
    float a = 2.0f * detail_3d::PI * static_cast<float>(i) / slices;
    sgl_v3f(end.x + rtop * cosf(a), end.y, end.z + rtop * sinf(a));
  }
  sgl_end();

  sgl_begin_line_strip();
  for (int i = 0; i <= slices; i++) {
    float a = 2.0f * detail_3d::PI * static_cast<float>(i) / slices;
    sgl_v3f(start.x + rbot * cosf(a), start.y, start.z + rbot * sinf(a));
  }
  sgl_end();

  sgl_begin_lines();
  for (int i = 0; i < slices; i++) {
    float a = 2.0f * detail_3d::PI * static_cast<float>(i) / slices;
    float ca = cosf(a), sa = sinf(a);
    sgl_v3f(start.x + rbot * ca, start.y, start.z + rbot * sa);
    sgl_v3f(end.x + rtop * ca, end.y, end.z + rtop * sa);
  }
  sgl_end();
}

inline void draw_ellipse_3d(Vector3Type center, float radius_x, float radius_z,
                            Color c) {
  constexpr int SEGMENTS = 24;
  detail_3d::set_color(c);
  sgl_begin_triangles();
  for (int i = 0; i < SEGMENTS; i++) {
    float a0 = 2.f * detail_3d::PI * static_cast<float>(i) / SEGMENTS;
    float a1 = 2.f * detail_3d::PI * static_cast<float>(i + 1) / SEGMENTS;
    sgl_v3f(center.x, center.y, center.z);
    sgl_v3f(center.x + radius_x * cosf(a0), center.y,
            center.z + radius_z * sinf(a0));
    sgl_v3f(center.x + radius_x * cosf(a1), center.y,
            center.z + radius_z * sinf(a1));
  }
  sgl_end();
}

// A hollow ellipse on the XZ plane, for splashes, selection circles and
// range rings. radius_x/radius_z name the middle of the band -- the same
// radii draw_ellipse_3d would fill to -- and thickness is how wide the
// band is in world units, because a one-pixel line disappears at game
// distance. It's quads rather than lines for the same reason. The inner
// radii come from shrinking each radius by half the thickness, which is
// exactly uniform on the axes and drifts a little between them on a very
// flat ellipse; a true offset curve isn't worth it for a ripple.
// Segments defaults to the filled version's 24.
inline void draw_ellipse_outline_3d(Vector3Type center, float radius_x,
                                    float radius_z, float thickness, Color c,
                                    int segments = 24) {
  if (radius_x <= 0.f || radius_z <= 0.f || thickness <= 0.f)
    return;
  segments = std::max(segments, 3);
  capture::record("ellipse_outline_3d",
                  RectangleType{center.x - radius_x, center.z - radius_z,
                                radius_x * 2, radius_z * 2},
                  c, "");
  const float half = thickness / 2.f;
  const float ox = radius_x + half, oz = radius_z + half;
  const float ix = std::max(radius_x - half, 0.f);
  const float iz = std::max(radius_z - half, 0.f);
  const auto vertex = [&](float rx, float rz, float a) {
    sgl_v3f(center.x + rx * cosf(a), center.y, center.z + rz * sinf(a));
  };
  detail_3d::set_color(c);
  sgl_begin_triangles();
  for (int i = 0; i < segments; i++) {
    const float a0 = 2.f * detail_3d::PI * static_cast<float>(i) / segments;
    const float a1 =
        2.f * detail_3d::PI * static_cast<float>(i + 1) / segments;
    // One batch for the whole ring, in the filled fan's winding.
    vertex(ox, oz, a0); vertex(ox, oz, a1); vertex(ix, iz, a1);
    vertex(ox, oz, a0); vertex(ix, iz, a1); vertex(ix, iz, a0);
  }
  sgl_end();
}

inline void draw_line_3d(Vector3Type a, Vector3Type b, Color c) {
  detail_3d::set_color(c);
  sgl_begin_lines();
  sgl_v3f(a.x, a.y, a.z);
  sgl_v3f(b.x, b.y, b.z);
  sgl_end();
}

inline Vector2Type get_world_to_screen(Vector3Type pos, Camera3D cam,
                                       int width, int height) {
  float sw = static_cast<float>(width);
  float sh = static_cast<float>(height);
  if (sw <= 0.f || sh <= 0.f) return {0, 0};
  float aspect = sw / sh;

  // View basis vectors
  float fx = cam.target.x - cam.position.x;
  float fy = cam.target.y - cam.position.y;
  float fz = cam.target.z - cam.position.z;
  float fl = sqrtf(fx * fx + fy * fy + fz * fz);
  if (fl < 1e-6f)
    return {0, 0};
  fx /= fl;
  fy /= fl;
  fz /= fl;

  float rx = fy * cam.up.z - fz * cam.up.y;
  float ry = fz * cam.up.x - fx * cam.up.z;
  float rz = fx * cam.up.y - fy * cam.up.x;
  float rl = sqrtf(rx * rx + ry * ry + rz * rz);
  if (rl < 1e-6f)
    return {0, 0};
  rx /= rl;
  ry /= rl;
  rz /= rl;

  float ux = ry * fz - rz * fy;
  float uy = rz * fx - rx * fz;
  float uz = rx * fy - ry * fx;

  float dx = pos.x - cam.position.x;
  float dy = pos.y - cam.position.y;
  float dz = pos.z - cam.position.z;
  float vx = rx * dx + ry * dy + rz * dz;
  float vy = ux * dx + uy * dy + uz * dz;
  float vz = fx * dx + fy * dy + fz * dz;

  if (cam.projection == 0) {
    if (vz < 0.001f)
      return {0, 0};
    float fov_rad = cam.fovy * detail_3d::PI / 180.0f;
    float half_h = tanf(fov_rad * 0.5f);
    float ndcx = vx / (vz * half_h * aspect);
    float ndcy = vy / (vz * half_h);
    return {(ndcx * 0.5f + 0.5f) * sw, (0.5f - ndcy * 0.5f) * sh};
  } else {
    float top = cam.fovy / 2.0f;
    float right_ext = top * aspect;
    float ndcx = vx / right_ext;
    float ndcy = vy / top;
    return {(ndcx * 0.5f + 0.5f) * sw, (0.5f - ndcy * 0.5f) * sh};
  }
}

inline Vector2Type get_world_to_screen(Vector3Type pos, Camera3D cam) {
  return get_world_to_screen(pos, cam,
                             static_cast<int>(detail_3d::screen_w()),
                             static_cast<int>(detail_3d::screen_h()));
}


namespace detail_mesh {
inline std::unordered_map<std::uint32_t, std::shared_ptr<CpuMesh>> &registry() {
  static std::unordered_map<std::uint32_t, std::shared_ptr<CpuMesh>> r;
  return r;
}
inline std::uint32_t &next_id() {
  static std::uint32_t id = 1;
  return id;
}
} // namespace detail_mesh

inline void draw_triangle_3d(Vector3Type v1, Vector3Type v2, Vector3Type v3,
                             Color c) {
  capture::record("triangle_3d",
                  RectangleType{v1.x, v1.z, v2.x - v1.x, v2.z - v1.z}, c, "");
  detail_3d::set_color(c);
  sgl_begin_triangles();
  sgl_v3f(v1.x, v1.y, v1.z);
  sgl_v3f(v2.x, v2.y, v2.z);
  sgl_v3f(v3.x, v3.y, v3.z);
  sgl_end();
}

namespace detail_billboard {
inline void quad(Camera3D &cam, TextureType texture, RectangleType source,
                 Vector3Type position, Vector3Type up, Vector2Type size,
                 Vector2Type origin, float rotation, Color tint) {
  capture::record("billboard",
                  RectangleType{position.x - size.x / 2,
                                position.z - size.y / 2, size.x, size.y},
                  tint, "");
  const auto basis = detail_3d::cam_basis(cam);
  if (!basis.valid)
    return;
  Vector3Type right = basis.right;
  Vector3Type upv = detail_3d::v3_norm(up);
  if (rotation != 0.f) {
    const float c = std::cos(rotation * DEG2RAD);
    const float s = std::sin(rotation * DEG2RAD);
    const Vector3Type r = detail_3d::v3_add(detail_3d::v3_scale(right, c),
                                            detail_3d::v3_scale(upv, s));
    upv = detail_3d::v3_add(detail_3d::v3_scale(right, -s),
                            detail_3d::v3_scale(upv, c));
    right = r;
  }
  const Vector3Type centre = detail_3d::v3_add(
      position, detail_3d::v3_add(
                    detail_3d::v3_scale(right, size.x / 2 - origin.x),
                    detail_3d::v3_scale(upv, size.y / 2 - origin.y)));
  const Vector3Type r = detail_3d::v3_scale(right, size.x / 2);
  const Vector3Type u = detail_3d::v3_scale(upv, size.y / 2);
  const Vector3Type p[4] = {
      detail_3d::v3_sub(detail_3d::v3_sub(centre, r), u),
      detail_3d::v3_sub(detail_3d::v3_add(centre, r), u),
      detail_3d::v3_add(detail_3d::v3_add(centre, r), u),
      detail_3d::v3_add(detail_3d::v3_sub(centre, r), u)};
  const float tw = texture.width > 0 ? texture.width : 1.f;
  const float th = texture.height > 0 ? texture.height : 1.f;
  const float u0 = source.x / tw, v0 = source.y / th;
  const float u1 = (source.x + source.width) / tw;
  const float v1 = (source.y + source.height) / th;
  const float uv[4][2] = {{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}};
  // Binding alone samples nothing: sokol-gl keeps texturing as a separate
  // enable, the way the 2D texture draws already treat it. Without this
  // the billboard rendered in its bare tint.
  sgl_enable_texture();
  sgl_texture({texture.view_id}, {texture.sampler_id});
  detail_3d::set_color(tint);
  sgl_begin_quads();
  for (int i = 0; i < 4; i++)
    sgl_v3f_t2f(p[i].x, p[i].y, p[i].z, uv[i][0], uv[i][1]);
  sgl_end();
  sgl_disable_texture();
}
} // namespace detail_billboard

inline void draw_billboard(Camera3D &cam, TextureType texture,
                           Vector3Type position, float size, Color tint) {
  detail_billboard::quad(cam, texture,
                         RectangleType{0, 0, texture.width, texture.height},
                         position, Vector3Type{0, 1, 0},
                         Vector2Type{size, size},
                         Vector2Type{size / 2, size / 2}, 0.f, tint);
}

inline void draw_billboard_rec(Camera3D &cam, TextureType texture,
                               RectangleType source, Vector3Type position,
                               Vector2Type size, Color tint) {
  detail_billboard::quad(cam, texture, source, position, Vector3Type{0, 1, 0},
                         size, Vector2Type{size.x / 2, size.y / 2}, 0.f, tint);
}

inline void draw_billboard_pro(Camera3D &cam, TextureType texture,
                               RectangleType source, Vector3Type position,
                               Vector3Type up, Vector2Type size,
                               Vector2Type origin, float rotation, Color tint) {
  detail_billboard::quad(cam, texture, source, position, up, size, origin,
                         rotation, tint);
}

inline MeshType upload_mesh(const CpuMesh &cpu) {
  if (!detail_3d::mesh_uploadable(cpu, false))
    return MeshType{};
  const std::uint32_t id = detail_mesh::next_id()++;
  detail_mesh::registry()[id] = std::make_shared<CpuMesh>(cpu);
  return MeshType{id};
}

namespace detail_3d {
// The first `wanted` triangles, indexed or not, with vertex colours
// multiplying the tint. Plain and textured draws share it, so a coloured
// mesh can't lose its colours by gaining a texture.
inline void emit_triangles(const CpuMesh &cpu, MatrixType transform,
                           Color tint, int wanted) {
  wanted = std::max(0, std::min(wanted, cpu.triangle_count()));
  if (wanted == 0)
    return;
  set_color(tint);
  sgl_begin_triangles();
  for (int t = 0; t < wanted; t++)
    for (int k = 0; k < 3; k++) {
      const std::size_t i = mesh_corner(cpu, t, k);
      if (!cpu.colors.empty())
        set_color(tinted(cpu.colors[i], tint));
      const Vector3Type v = transform_point(transform, cpu.vertices[i]);
      const Vector2Type tc =
          i < cpu.texcoords.size() ? cpu.texcoords[i] : Vector2Type{0, 0};
      sgl_v3f_t2f(v.x, v.y, v.z, tc.x, tc.y);
    }
  sgl_end();
}

// Sokol-gl was never the obstacle here: the 2D texture draws already
// enable texturing and bind a view and sampler, and the mesh path already
// emitted texcoords nobody sampled.
inline bool draw_textured_cpu_mesh(const CpuMesh &mesh, TextureType texture,
                                   MatrixType transform, Color tint) {
  if (texture.view_id == 0 || texture.sampler_id == 0 ||
      mesh.triangle_count() == 0 || !mesh_uploadable(mesh, false))
    return false;
  sgl_enable_texture();
  sgl_texture({texture.view_id}, {texture.sampler_id});
  emit_triangles(mesh, transform, tint, mesh.triangle_count());
  sgl_disable_texture();
  return true;
}
} // namespace detail_3d

inline void draw_mesh_triangles(MeshType &mesh, MatrixType transform,
                                Color tint, int triangle_count) {
  capture::record("mesh", RectangleType{transform.m12, transform.m14, 0, 0},
                  tint, "");
  auto it = detail_mesh::registry().find(mesh.id);
  if (it == detail_mesh::registry().end())
    return;
  detail_3d::emit_triangles(*it->second, transform, tint, triangle_count);
}

// The caller's texture, bound only for this draw and unbound after it.
// Nothing here owns or releases it, and an empty texture or an unloaded
// mesh draws nothing.
inline void draw_mesh_textured(MeshType &mesh, TextureType texture,
                               MatrixType transform, Color tint) {
  auto it = detail_mesh::registry().find(mesh.id);
  if (it == detail_mesh::registry().end())
    return;
  if (detail_3d::draw_textured_cpu_mesh(*it->second, texture, transform,
                                        tint))
    capture::record("mesh_textured",
                    RectangleType{transform.m12, transform.m14, 0, 0}, tint,
                    "");
}

inline void draw_mesh(MeshType &mesh, MatrixType transform, Color tint) {
  auto it = detail_mesh::registry().find(mesh.id);
  draw_mesh_triangles(mesh, transform, tint,
                      it == detail_mesh::registry().end()
                          ? 0
                          : it->second->triangle_count());
}

inline BoundingBoxType get_mesh_bounding_box(MeshType &mesh) {
  auto it = detail_mesh::registry().find(mesh.id);
  return it == detail_mesh::registry().end() ? BoundingBoxType{}
                                            : mesh_bounds(*it->second);
}

inline void unload_mesh(MeshType &mesh) {
  detail_mesh::registry().erase(mesh.id);
  mesh = MeshType{};
}

inline MeshType &unit_cube_mesh() {
  static MeshType cube = upload_mesh(mesh_cube(1.f, 1.f, 1.f));
  return cube;
}

} // namespace afterhours
