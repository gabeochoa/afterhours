#pragma once

#include <memory>
#include <unordered_map>

#include "../../capture.h"
#include "budget.h"
#include "../../developer.h"
#include "../../low_level_state.h"
#include "../../plugins/color.h"

namespace afterhours {

namespace detail_lowlevel {
inline bool backend_clear_depth() {
  capture::record("clear_depth", RectangleType{0, 0, 0, 0},
                  Color{255, 255, 255, 255}, "");
  return true;
}
} // namespace detail_lowlevel

// Headless 3D: draws record through capture::record (ops visible to
// expect_drawn) instead of logging @notimplemented; projection math is
// real so layout/picking tests work without a GPU.

namespace detail_mesh {
inline std::unordered_map<std::uint32_t, std::shared_ptr<CpuMesh>> &registry() {
  static std::unordered_map<std::uint32_t, std::shared_ptr<CpuMesh>> r;
  return r;
}
inline std::uint32_t &next_id() {
  static std::uint32_t id = 1;
  return id;
}
inline void record_at(const char *op, Vector3Type pos, Color c) {
  capture::record(op, RectangleType{pos.x, pos.z, 0, 0}, c, "");
  psx::budget::add_primitives(1);
}
} // namespace detail_mesh

inline void begin_3d(Camera3D &) {}
inline void end_3d() {}

inline void draw_cube(Vector3Type pos, float w, float h, float d, Color c) {
  (void)w; (void)h; (void)d;
  detail_mesh::record_at("cube", pos, c);
}
inline void draw_cube_wires(Vector3Type pos, float, float, float, Color c) {
  detail_mesh::record_at("cube_wires", pos, c);
}
inline void draw_plane(Vector3Type center, Vector2Type, Color c) {
  detail_mesh::record_at("plane", center, c);
}
inline void draw_sphere(Vector3Type pos, float, Color c) {
  detail_mesh::record_at("sphere", pos, c);
}
inline void draw_sphere_wires(Vector3Type pos, float, int, int, Color c) {
  detail_mesh::record_at("sphere_wires", pos, c);
}
inline void draw_cylinder(Vector3Type pos, float, float, float, int, Color c) {
  detail_mesh::record_at("cylinder", pos, c);
}
inline void draw_cylinder_wires(Vector3Type start, Vector3Type, float, float,
                                int, Color c) {
  detail_mesh::record_at("cylinder_wires", start, c);
}
inline void draw_cylinder_ex(Vector3Type start, Vector3Type, float, float,
                             int, Color c) {
  detail_mesh::record_at("cylinder", start, c);
}
inline void draw_ellipse_3d(Vector3Type center, float, float, Color c) {
  detail_mesh::record_at("ellipse_3d", center, c);
}
// Recorded as one ring, not as the quads a real backend draws. See the
// raylib version for what the radii and thickness mean.
inline void draw_ellipse_outline_3d(Vector3Type center, float radius_x,
                                    float radius_z, float thickness, Color c,
                                    int = 24) {
  if (radius_x <= 0.f || radius_z <= 0.f || thickness <= 0.f)
    return;
  detail_mesh::record_at("ellipse_outline_3d", center, c);
}
inline void draw_line_3d(Vector3Type a, Vector3Type, Color c) {
  detail_mesh::record_at("line_3d", a, c);
}
inline void draw_triangle_3d(Vector3Type v1, Vector3Type, Vector3Type,
                             Color c) {
  detail_mesh::record_at("triangle_3d", v1, c);
}
inline void draw_billboard(Camera3D &, TextureType, Vector3Type position,
                           float, Color tint) {
  detail_mesh::record_at("billboard", position, tint);
}
inline void draw_billboard_rec(Camera3D &, TextureType, RectangleType,
                               Vector3Type position, Vector2Type, Color tint) {
  detail_mesh::record_at("billboard", position, tint);
}
inline void draw_billboard_pro(Camera3D &, TextureType, RectangleType,
                               Vector3Type position, Vector3Type, Vector2Type,
                               Vector2Type, float, Color tint) {
  detail_mesh::record_at("billboard", position, tint);
}

inline Vector2Type get_world_to_screen(Vector3Type pos, Camera3D cam, int width,
                                       int height) {
  const auto basis = detail_3d::cam_basis(cam);
  if (!basis.valid || width <= 0 || height <= 0)
    return {0, 0};
  const Vector3Type d = detail_3d::v3_sub(pos, cam.position);
  const float vx = detail_3d::v3_dot(basis.right, d);
  const float vy = detail_3d::v3_dot(basis.up, d);
  const float vz = detail_3d::v3_dot(basis.forward, d);
  const float aspect = static_cast<float>(width) / height;
  if (cam.projection == camera::PERSPECTIVE) {
    if (vz < 0.001f)
      return {0, 0};
    const float half_h = std::tan(cam.fovy * DEG2RAD * 0.5f);
    return {(vx / (vz * half_h * aspect) * 0.5f + 0.5f) * width,
            (0.5f - vy / (vz * half_h) * 0.5f) * height};
  }
  const float top = cam.fovy / 2.f;
  const float right = top * aspect;
  return {(vx / right * 0.5f + 0.5f) * width,
          (0.5f - vy / top * 0.5f) * height};
}

inline Vector2Type get_world_to_screen(Vector3Type pos, Camera3D cam) {
  return get_world_to_screen(pos, cam, 1280, 720);
}

inline MeshType upload_mesh(const CpuMesh &cpu) {
  if (!detail_3d::mesh_uploadable(cpu, false))
    return MeshType{};
  const std::uint32_t id = detail_mesh::next_id()++;
  detail_mesh::registry()[id] = std::make_shared<CpuMesh>(cpu);
  return MeshType{id};
}

inline void draw_mesh(MeshType &mesh, MatrixType transform, Color tint) {
  (void)mesh;
  detail_mesh::record_at("mesh",
                         Vector3Type{transform.m12, transform.m13, transform.m14},
                         tint);
}

// Recorded like a whole mesh; the registry keeps the real CpuMesh, so a
// test can still read its colours and triangle count back.
inline void draw_mesh_triangles(MeshType &mesh, MatrixType transform,
                                Color tint, int triangle_count) {
  if (triangle_count <= 0)
    return;
  draw_mesh(mesh, transform, tint);
}

namespace detail_3d {
// No GPU to sample anything with, so the honest answer is an accounted
// draw the capture list can see, never invented pixels. Zero-sized
// textures and empty geometry still read as not drawable.
inline bool draw_textured_cpu_mesh(const CpuMesh &mesh, TextureType texture,
                                   MatrixType, Color) {
  if (texture.width <= 0.f || texture.height <= 0.f ||
      mesh.triangle_count() == 0 ||
      !mesh_uploadable(mesh, false))
    return false;
  psx::budget::add_primitives(mesh.triangle_count());
  return true;
}
} // namespace detail_3d

inline void draw_mesh_textured(MeshType &mesh, TextureType texture,
                               MatrixType transform, Color tint) {
  auto it = detail_mesh::registry().find(mesh.id);
  if (it == detail_mesh::registry().end() ||
      !detail_3d::draw_textured_cpu_mesh(*it->second, texture, transform,
                                         tint))
    return;
  detail_mesh::record_at(
      "mesh_textured",
      Vector3Type{transform.m12, transform.m13, transform.m14}, tint);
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
