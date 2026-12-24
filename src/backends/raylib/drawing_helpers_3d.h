
#pragma once

#include <algorithm>
#include <cmath>

#include "../../capture.h"
#include "../../developer.h"
#include "../../low_level_draw.h"
#include "../../plugins/color.h"

namespace afterhours {

inline void begin_3d(Camera3D &cam) {
  const float aspect = raylib::GetScreenHeight() > 0
                           ? static_cast<float>(raylib::GetScreenWidth()) /
                                 static_cast<float>(raylib::GetScreenHeight())
                           : 1.f;
  detail_lowlevel::sync_begin_3d(cam, aspect);
  raylib::BeginMode3D(cam);
}
inline void end_3d() { raylib::EndMode3D(); }

inline void draw_cube(raylib::Vector3 pos, float w, float h, float d,
                      Color c) {
  raylib::DrawCube(pos, w, h, d, c);
}

inline void draw_cube_wires(raylib::Vector3 pos, float w, float h, float d,
                            Color c) {
  raylib::DrawCubeWiresV(pos, {w, h, d}, c);
}

inline void draw_plane(raylib::Vector3 center, Vector2Type size, Color c) {
  raylib::DrawPlane(center, size, c);
}

inline void draw_sphere(raylib::Vector3 pos, float radius, Color c) {
  raylib::DrawSphere(pos, radius, c);
}

inline void draw_sphere_wires(raylib::Vector3 pos, float radius, int rings,
                              int slices, Color c) {
  raylib::DrawSphereWires(pos, radius, rings, slices, c);
}

inline void draw_cylinder(raylib::Vector3 pos, float rtop, float rbot, float h,
                          int slices, Color c) {
  raylib::DrawCylinder(pos, rtop, rbot, h, slices, c);
}

inline void draw_cylinder_ex(Vector3Type start, Vector3Type end,
                             float start_radius, float end_radius, int sides,
                             Color color) {
  raylib::DrawCylinderEx(start, end, start_radius, end_radius, sides, color);
}

inline void draw_cylinder_wires(raylib::Vector3 start, raylib::Vector3 end,
                                float rtop, float rbot, int slices, Color c) {
  raylib::DrawCylinderWiresEx(start, end, rtop, rbot, slices, c);
}

inline void draw_ellipse_3d(raylib::Vector3 center, float radius_x,
                            float radius_z, Color c) {
  constexpr int SEGMENTS = 24;
  for (int i = 0; i < SEGMENTS; i++) {
    const float a0 = 360.f * static_cast<float>(i) / SEGMENTS * DEG2RAD;
    const float a1 = 360.f * static_cast<float>(i + 1) / SEGMENTS * DEG2RAD;
    raylib::DrawTriangle3D(
        center,
        {center.x + radius_x * std::cos(a1), center.y,
         center.z + radius_z * std::sin(a1)},
        {center.x + radius_x * std::cos(a0), center.y,
         center.z + radius_z * std::sin(a0)},
        c);
  }
}

inline void draw_line_3d(raylib::Vector3 a, raylib::Vector3 b, Color c) {
  raylib::DrawLine3D(a, b, c);
}

inline Vector2Type get_world_to_screen(Vector3Type position, Camera3D camera,
                                       int width, int height) {
  return raylib::GetWorldToScreenEx(position, camera, width, height);
}

inline Vector2Type get_world_to_screen(raylib::Vector3 pos, Camera3D cam) {
  // graphics:: wrappers so headless runs resolve the render-target size
  // instead of raylib's window size (0 with no window).
  return get_world_to_screen(pos, cam, graphics::get_screen_width(),
                             graphics::get_screen_height());
}


inline void draw_triangle_3d(Vector3Type v1, Vector3Type v2, Vector3Type v3,
                             Color c) {
  capture::record("triangle_3d",
                  RectangleType{v1.x, v1.z, v2.x - v1.x, v2.z - v1.z}, c, "");
  raylib::DrawTriangle3D(v1, v2, v3, c);
}

inline void draw_billboard(Camera3D &cam, TextureType texture,
                           Vector3Type position, float size, Color tint) {
  capture::record("billboard",
                  RectangleType{position.x - size / 2, position.z - size / 2,
                                size, size},
                  tint, "");
  raylib::DrawBillboard(cam, texture, position, size, tint);
}

inline void draw_billboard_rec(Camera3D &cam, TextureType texture,
                               RectangleType source, Vector3Type position,
                               Vector2Type size, Color tint) {
  capture::record("billboard",
                  RectangleType{position.x - size.x / 2,
                                position.z - size.y / 2, size.x, size.y},
                  tint, "");
  raylib::DrawBillboardRec(cam, texture, source, position, size, tint);
}

inline void draw_billboard_pro(Camera3D &cam, TextureType texture,
                               RectangleType source, Vector3Type position,
                               Vector3Type up, Vector2Type size,
                               Vector2Type origin, float rotation,
                               Color tint) {
  capture::record("billboard",
                  RectangleType{position.x - size.x / 2,
                                position.z - size.y / 2, size.x, size.y},
                  tint, "");
  raylib::DrawBillboardPro(cam, texture, source, position, up, size, origin,
                           rotation, tint);
}

inline MeshType upload_mesh(const CpuMesh &cpu) {
  MeshType mesh{};
  if (!detail_3d::mesh_uploadable(cpu, true))
    return mesh;
  mesh.vertexCount = static_cast<int>(cpu.vertices.size());
  mesh.triangleCount = cpu.triangle_count();
  const size_t nv = cpu.vertices.size();
  mesh.vertices = static_cast<float *>(
      raylib::MemAlloc(static_cast<unsigned int>(nv * 3 * sizeof(float))));
  mesh.normals = static_cast<float *>(
      raylib::MemAlloc(static_cast<unsigned int>(nv * 3 * sizeof(float))));
  mesh.texcoords = static_cast<float *>(
      raylib::MemAlloc(static_cast<unsigned int>(nv * 2 * sizeof(float))));
  // Null rather than a zero-byte allocation: that's how raylib tells a
  // non-indexed mesh from an indexed one, in UploadMesh and DrawMesh both.
  if (cpu.indexed())
    mesh.indices = static_cast<unsigned short *>(raylib::MemAlloc(
        static_cast<unsigned int>(cpu.indices.size() *
                                  sizeof(unsigned short))));
  // Same idea for colours. An uncoloured mesh gets no colour buffer at
  // all, so nothing about its draw changes.
  if (!cpu.colors.empty())
    mesh.colors = static_cast<unsigned char *>(
        raylib::MemAlloc(static_cast<unsigned int>(nv * 4)));
  for (size_t i = 0; i < nv; i++) {
    mesh.vertices[i * 3] = cpu.vertices[i].x;
    mesh.vertices[i * 3 + 1] = cpu.vertices[i].y;
    mesh.vertices[i * 3 + 2] = cpu.vertices[i].z;
    const Vector3Type n =
        i < cpu.normals.size() ? cpu.normals[i] : Vector3Type{0, 1, 0};
    mesh.normals[i * 3] = n.x;
    mesh.normals[i * 3 + 1] = n.y;
    mesh.normals[i * 3 + 2] = n.z;
    const Vector2Type t =
        i < cpu.texcoords.size() ? cpu.texcoords[i] : Vector2Type{0, 0};
    mesh.texcoords[i * 2] = t.x;
    mesh.texcoords[i * 2 + 1] = t.y;
    if (mesh.colors) {
      mesh.colors[i * 4] = cpu.colors[i].r;
      mesh.colors[i * 4 + 1] = cpu.colors[i].g;
      mesh.colors[i * 4 + 2] = cpu.colors[i].b;
      mesh.colors[i * 4 + 3] = cpu.colors[i].a;
    }
  }
  for (size_t i = 0; i < cpu.indices.size(); i++)
    mesh.indices[i] = static_cast<unsigned short>(cpu.indices[i]);
  raylib::UploadMesh(&mesh, false);
  return mesh;
}

inline void draw_mesh(MeshType &mesh, MatrixType transform, Color tint) {
  capture::record("mesh", RectangleType{transform.m12, transform.m14, 0, 0},
                  tint, "");
  static raylib::Material material = raylib::LoadMaterialDefault();
  material.maps[raylib::MATERIAL_MAP_DIFFUSE].color = tint;
  raylib::DrawMesh(mesh, material, transform);
}

// Draw the first triangle_count triangles. A pile that loses stones keeps
// its upload and shrinks the range instead of rebuilding a mesh per throw,
// which only works because the geometry was ordered with that in mind --
// this is a prefix, not a window, and raylib's DrawMesh is why: it always
// starts at zero. Counts past the mesh clamp, and zero draws nothing.
inline void draw_mesh_triangles(MeshType &mesh, MatrixType transform,
                                Color tint, int triangle_count) {
  const int total = mesh.triangleCount;
  const int wanted = std::max(0, std::min(triangle_count, total));
  if (wanted == 0)
    return;
  const int vertices = mesh.vertexCount;
  mesh.triangleCount = wanted;
  // Indexed draws count elements, non-indexed ones count vertices.
  if (!mesh.indices)
    mesh.vertexCount = wanted * 3;
  draw_mesh(mesh, transform, tint);
  mesh.triangleCount = total;
  mesh.vertexCount = vertices;
}

inline BoundingBoxType get_mesh_bounding_box(MeshType &mesh) {
  return raylib::GetMeshBoundingBox(mesh);
}

inline void unload_mesh(MeshType &mesh) {
  if (mesh.vertexCount > 0)
    raylib::UnloadMesh(mesh);
  mesh = MeshType{};
}

inline MeshType &unit_cube_mesh() {
  static MeshType cube = upload_mesh(mesh_cube(1.f, 1.f, 1.f));
  return cube;
}

} // namespace afterhours
