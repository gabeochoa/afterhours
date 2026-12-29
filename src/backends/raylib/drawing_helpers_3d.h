
#pragma once

#include <algorithm>
#include <cmath>

#include "../../capture.h"
#include "../../developer.h"
#include "../../low_level_draw.h"
#include "../../plugins/color.h"

namespace afterhours {

namespace detail_3d {
// BeginMode3D pushes the projection but loads the modelview outright, and
// EndMode3D identities it. A model drawn from a custom draw would lose
// the clip detour, world camera, or UI matrix for everything after it.
struct Saved2D {
  MatrixType modelview;
  std::vector<MatrixType> transforms;
  bool shader = false;
};
inline std::vector<Saved2D> &saved_modelviews() {
  static std::vector<Saved2D> saved;
  return saved;
}
} // namespace detail_3d

inline void begin_3d(Camera3D &cam) {
  // The bound target, not the screen: BeginMode3D takes its aspect from
  // the framebuffer, and the shadow state has to agree with it.
  const float aspect = raylib::GetRenderHeight() > 0
                           ? static_cast<float>(raylib::GetRenderWidth()) /
                                 static_cast<float>(raylib::GetRenderHeight())
                           : 1.f;
  detail_lowlevel::sync_begin_3d(cam, aspect);
  // rlgl would apply a UI matrix to every immediate 3D vertex on the CPU,
  // and a projective or element shader would shade the model as UI. The
  // 3D camera owns this pass; the 2D state comes back at the end.
  detail_3d::Saved2D saved{raylib::rlGetMatrixModelview(),
                            raylib_transform_detail::suspend(),
                            !graphics::shader_mode_stack().empty()};
  if (saved.shader)
    raylib::EndShaderMode();
  detail_3d::saved_modelviews().push_back(std::move(saved));
  raylib::BeginMode3D(cam);
}
inline void end_3d() {
  raylib::EndMode3D();
  detail_lowlevel::sync_end_3d();
  if (detail_3d::saved_modelviews().empty())
    return;
  auto saved = std::move(detail_3d::saved_modelviews().back());
  detail_3d::saved_modelviews().pop_back();
  raylib::rlSetMatrixModelview(saved.modelview);
  raylib_transform_detail::restore(std::move(saved.transforms));
  if (saved.shader && !graphics::shader_mode_stack().empty())
    raylib::BeginShaderMode(graphics::shader_mode_stack().back());
}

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
  const auto point = [&](float rx, float rz, float a) {
    return raylib::Vector3{center.x + rx * std::cos(a), center.y,
                           center.z + rz * std::sin(a)};
  };
  for (int i = 0; i < segments; i++) {
    const float a0 = 360.f * static_cast<float>(i) / segments * DEG2RAD;
    const float a1 = 360.f * static_cast<float>(i + 1) / segments * DEG2RAD;
    // Same winding as the filled fan above, so backface culling treats
    // both as facing up.
    const auto o0 = point(ox, oz, a0), o1 = point(ox, oz, a1);
    const auto i0 = point(ix, iz, a0), i1 = point(ix, iz, a1);
    raylib::DrawTriangle3D(o1, o0, i0, c);
    raylib::DrawTriangle3D(o1, i0, i1, c);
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

namespace detail_mesh {
// The one default material both mesh draws borrow. It is never unloaded,
// on purpose: raylib's UnloadMaterial unloads every map's texture along
// with the material, so unloading a material that merely pointed at a
// caller's atlas would free the atlas out from under the game. That trap
// is why games shouldn't build this material themselves.
inline raylib::Material &default_material() {
  static raylib::Material material = raylib::LoadMaterialDefault();
  return material;
}
} // namespace detail_mesh

inline void draw_mesh(MeshType &mesh, MatrixType transform, Color tint) {
  capture::record("mesh", RectangleType{transform.m12, transform.m14, 0, 0},
                  tint, "");
  raylib::Material &material = detail_mesh::default_material();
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
// Draw an uploaded mesh with the caller's texture and no caller-built
// material. The texture stays the caller's: the borrowed default material
// points at it only for the length of the draw and puts its own white
// texture back afterwards, so nothing here can unload it, and unloading
// the mesh later
// can't either. An empty texture or mesh draws nothing rather than a
// white mesh that looks like a texture that failed to decode.
inline void draw_mesh_textured(MeshType &mesh, TextureType texture,
                               MatrixType transform, Color tint) {
  if (mesh.vertexCount <= 0 || texture.id == 0)
    return;
  capture::record("mesh_textured",
                  RectangleType{transform.m12, transform.m14, 0, 0}, tint,
                  "");
  raylib::Material &material = detail_mesh::default_material();
  auto &diffuse = material.maps[raylib::MATERIAL_MAP_DIFFUSE];
  // The default material's diffuse texture is raylib's white texel, and
  // clearing it turns every later plain mesh black. Put back exactly what
  // was there rather than guessing.
  const TextureType previous = diffuse.texture;
  diffuse.texture = texture;
  diffuse.color = tint;
  raylib::DrawMesh(mesh, material, transform);
  diffuse.texture = previous;
  diffuse.color = Color{255, 255, 255, 255};
}

namespace detail_3d {
inline bool draw_textured_cpu_mesh(const CpuMesh &mesh, TextureType texture,
                                   MatrixType transform, Color tint) {
  if (texture.id == 0 || mesh.triangle_count() == 0 ||
      !mesh_uploadable(mesh, false))
    return false;
  raylib::rlCheckRenderBatchLimit(mesh.triangle_count() * 3);
  raylib::rlBegin(RL_TRIANGLES);
  // After rlBegin, not before: rlgl resets the batch to its default white
  // texture whenever the draw mode changes, so a texture set first would
  // be silently dropped and the shape would render in its bare tint.
  raylib::rlSetTexture(texture.id);
  raylib::rlColor4ub(tint.r, tint.g, tint.b, tint.a);
  for (int t = 0; t < mesh.triangle_count(); t++)
    for (int k = 0; k < 3; k++) {
      const std::size_t i = mesh_corner(mesh, t, k);
      if (!mesh.colors.empty()) {
        const Color c = tinted(mesh.colors[i], tint);
        raylib::rlColor4ub(c.r, c.g, c.b, c.a);
      }
      const Vector3Type v = transform_point(transform, mesh.vertices[i]);
      const Vector3Type n = transform_direction(
          transform, i < mesh.normals.size() ? mesh.normals[i]
                                             : Vector3Type{0, 1, 0});
      const Vector2Type tc =
          i < mesh.texcoords.size() ? mesh.texcoords[i] : Vector2Type{0, 0};
      raylib::rlNormal3f(n.x, n.y, n.z);
      raylib::rlTexCoord2f(tc.x, tc.y);
      raylib::rlVertex3f(v.x, v.y, v.z);
    }
  raylib::rlEnd();
  raylib::rlSetTexture(0);
  // Flush while the caller's 3D matrices and depth state are still the
  // live ones. Left in the batch, these triangles otherwise draw whenever
  // raylib next decides to flush, which is how a cube loses its hidden
  // faces to whichever face happened to be emitted last.
  raylib::rlDrawRenderBatchActive();
  return true;
}
} // namespace detail_3d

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
