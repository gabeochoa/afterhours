
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "capture.h"
#include "developer.h"
#include "logging.h"
// graphics.h only exists where a graphics API does (raylib/sokol): the none
// and psx backends have no PlatformAPI. The window/input-driven helpers
// below (screen-size ray, update_camera) are guarded to the same condition.
#if !defined(AFTER_HOURS_USE_NONE) && !defined(AFTER_HOURS_USE_PSX)
#include "graphics.h"
#endif
#include "plugins/color.h"
#include "low_level_draw.h"
#include "low_level_state.h"
#include "plugins/key_codes.h"
#include "plugins/math3d.h"
#include "plugins/camera.h" // camera::PERSPECTIVE etc.; one owner of the name

namespace afterhours {

// CPU mesh: the backend-free geometry builders produce. upload_mesh()
// (per backend) turns one into a drawable MeshType.
//
// Two shapes are both first-class. Indexed, which is what the builders
// make, shares vertices through indices. Non-indexed leaves indices empty
// and stores three vertices per triangle, which is what a chunk of shaded
// scenery or a pile of stones naturally is; draw_mesh_triangles can then
// draw a shrinking prefix of it without re-uploading anything.
//
// colors is optional and empty by default. Filled, it holds one RGBA per
// vertex and multiplies the draw's tint, so one mesh can carry a whole
// quarry's tints in a single draw instead of a mesh per tint. Empty, the
// upload doesn't create a colour stream at all, which is why an uncoloured
// mesh still renders exactly as it did before this existed.
//
// Indices are 32-bit here, but raylib's Mesh stores them in 16 bits. That
// backend refuses an index past 65535 with an error and an empty mesh
// rather than narrowing it into a different vertex; a non-indexed mesh has
// no such cap, and neither do the other backends, which keep the CpuMesh.
struct CpuMesh {
  std::vector<Vector3Type> vertices;
  std::vector<Vector3Type> normals;
  std::vector<Vector2Type> texcoords;
  std::vector<Color> colors;
  std::vector<std::uint32_t> indices;

  bool indexed() const { return !indices.empty(); }
  int triangle_count() const {
    return static_cast<int>((indexed() ? indices.size() : vertices.size()) /
                            3);
  }
};

namespace detail_3d {

inline Vector3Type v3_add(Vector3Type a, Vector3Type b) {
  return {a.x + b.x, a.y + b.y, a.z + b.z};
}
inline Vector3Type v3_sub(Vector3Type a, Vector3Type b) {
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}
inline Vector3Type v3_scale(Vector3Type a, float s) {
  return {a.x * s, a.y * s, a.z * s};
}
inline float v3_dot(Vector3Type a, Vector3Type b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline Vector3Type v3_cross(Vector3Type a, Vector3Type b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
          a.x * b.y - a.y * b.x};
}
inline float v3_len(Vector3Type a) { return std::sqrt(v3_dot(a, a)); }
inline Vector3Type v3_norm(Vector3Type a) {
  const float l = v3_len(a);
  return l > 1e-8f ? v3_scale(a, 1.f / l) : Vector3Type{0, 0, 0};
}

inline Vector3Type transform_point(const MatrixType &m, Vector3Type p) {
  return {m.m0 * p.x + m.m4 * p.y + m.m8 * p.z + m.m12,
          m.m1 * p.x + m.m5 * p.y + m.m9 * p.z + m.m13,
          m.m2 * p.x + m.m6 * p.y + m.m10 * p.z + m.m14};
}
inline Vector3Type transform_direction(const MatrixType &m, Vector3Type d) {
  return v3_norm({m.m0 * d.x + m.m4 * d.y + m.m8 * d.z,
                  m.m1 * d.x + m.m5 * d.y + m.m9 * d.z,
                  m.m2 * d.x + m.m6 * d.y + m.m10 * d.z});
}

// Which vertex a triangle corner is, for either shape. Callers have
// already validated the mesh, so this doesn't check again.
inline std::size_t mesh_corner(const CpuMesh &mesh, std::size_t triangle,
                               int corner) {
  const std::size_t i = triangle * 3 + static_cast<std::size_t>(corner);
  return mesh.indexed() ? mesh.indices[i] : i;
}

// Upload-time checks, shared so every backend refuses the same meshes.
// u16_indices is raylib's limit, not the format's.
inline bool mesh_uploadable(const CpuMesh &cpu, bool u16_indices) {
  if (!cpu.colors.empty() && cpu.colors.size() != cpu.vertices.size()) {
    log_error("upload_mesh: {} colours for {} vertices; colours are one per "
              "vertex or none at all",
              cpu.colors.size(), cpu.vertices.size());
    return false;
  }
  for (const std::uint32_t index : cpu.indices) {
    if (index >= cpu.vertices.size()) {
      log_error("upload_mesh: index {} past {} vertices", index,
                cpu.vertices.size());
      return false;
    }
    if (u16_indices && index > 65535) {
      log_error("upload_mesh: index {} doesn't fit raylib's 16-bit indices "
                "(65536 vertices is the cap); split the mesh or upload it "
                "non-indexed, which has no cap",
                index);
      return false;
    }
  }
  return true;
}

// A vertex colour times the draw's tint, as raylib's default shader does
// with colDiffuse.
inline Color tinted(Color vertex, Color tint) {
  const auto channel = [](unsigned char a, unsigned char b) {
    return static_cast<unsigned char>(a * b / 255);
  };
  return {channel(vertex.r, tint.r), channel(vertex.g, tint.g),
          channel(vertex.b, tint.b), channel(vertex.a, tint.a)};
}

inline void push_quad(CpuMesh &mesh, Vector3Type a, Vector3Type b,
                      Vector3Type c, Vector3Type d) {
  const Vector3Type n = v3_norm(v3_cross(v3_sub(b, a), v3_sub(d, a)));
  const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
  mesh.vertices.insert(mesh.vertices.end(), {a, b, c, d});
  mesh.normals.insert(mesh.normals.end(), {n, n, n, n});
  mesh.texcoords.insert(mesh.texcoords.end(),
                        {{0, 1}, {1, 1}, {1, 0}, {0, 0}});
  mesh.indices.insert(mesh.indices.end(),
                      {base, base + 1, base + 2, base, base + 2, base + 3});
}

} // namespace detail_3d

inline CpuMesh mesh_cube(float width, float height, float length) {
  CpuMesh mesh;
  const float x = width / 2, y = height / 2, z = length / 2;
  detail_3d::push_quad(mesh, {-x, -y, z}, {x, -y, z}, {x, y, z}, {-x, y, z});
  detail_3d::push_quad(mesh, {x, -y, -z}, {-x, -y, -z}, {-x, y, -z}, {x, y, -z});
  detail_3d::push_quad(mesh, {-x, y, z}, {x, y, z}, {x, y, -z}, {-x, y, -z});
  detail_3d::push_quad(mesh, {-x, -y, -z}, {x, -y, -z}, {x, -y, z}, {-x, -y, z});
  detail_3d::push_quad(mesh, {x, -y, z}, {x, -y, -z}, {x, y, -z}, {x, y, z});
  detail_3d::push_quad(mesh, {-x, -y, -z}, {-x, -y, z}, {-x, y, z}, {-x, y, -z});
  return mesh;
}

inline CpuMesh mesh_plane(float width, float length, int res_x, int res_z) {
  CpuMesh mesh;
  res_x = std::max(1, res_x);
  res_z = std::max(1, res_z);
  for (int zi = 0; zi < res_z; zi++)
    for (int xi = 0; xi < res_x; xi++) {
      const float x0 = -width / 2 + width * xi / res_x;
      const float x1 = -width / 2 + width * (xi + 1) / res_x;
      const float z0 = -length / 2 + length * zi / res_z;
      const float z1 = -length / 2 + length * (zi + 1) / res_z;
      detail_3d::push_quad(mesh, {x0, 0, z1}, {x1, 0, z1}, {x1, 0, z0},
                           {x0, 0, z0});
    }
  return mesh;
}

inline CpuMesh mesh_sphere(float radius, int rings, int slices) {
  CpuMesh mesh;
  rings = std::max(2, rings);
  slices = std::max(3, slices);
  for (int ring = 0; ring < rings; ring++) {
    const float phi0 = PI * ring / rings;
    const float phi1 = PI * (ring + 1) / rings;
    for (int slice = 0; slice < slices; slice++) {
      const float th0 = 2 * PI * slice / slices;
      const float th1 = 2 * PI * (slice + 1) / slices;
      const auto pt = [&](float phi, float th) {
        return Vector3Type{radius * std::sin(phi) * std::cos(th),
                           radius * std::cos(phi),
                           radius * std::sin(phi) * std::sin(th)};
      };
      const Vector3Type a = pt(phi0, th0), b = pt(phi0, th1),
                      c = pt(phi1, th1), d = pt(phi1, th0);
      const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
      mesh.vertices.insert(mesh.vertices.end(), {a, b, c, d});
      for (Vector3Type v : {a, b, c, d})
        mesh.normals.push_back(detail_3d::v3_norm(v));
      // Real spherical UVs. Every quad used to carry the whole texture,
      // so a striped sphere came out as a checkerboard of stripes.
      const float u0 = static_cast<float>(slice) / slices;
      const float u1 = static_cast<float>(slice + 1) / slices;
      const float v0 = static_cast<float>(ring) / rings;
      const float v1 = static_cast<float>(ring + 1) / rings;
      mesh.texcoords.insert(mesh.texcoords.end(),
                            {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}});
      mesh.indices.insert(mesh.indices.end(),
                          {base, base + 1, base + 2, base, base + 2, base + 3});
    }
  }
  return mesh;
}

inline CpuMesh mesh_cylinder(float radius_top, float radius_bottom,
                             float height, int slices) {
  CpuMesh mesh;
  slices = std::max(3, slices);
  const float hy = height / 2;
  for (int i = 0; i < slices; i++) {
    const float a0 = 2 * PI * i / slices;
    const float a1 = 2 * PI * (i + 1) / slices;
    const Vector3Type b0{radius_bottom * std::cos(a0), -hy,
                         radius_bottom * std::sin(a0)};
    const Vector3Type b1{radius_bottom * std::cos(a1), -hy,
                         radius_bottom * std::sin(a1)};
    const Vector3Type t0{radius_top * std::cos(a0), hy,
                         radius_top * std::sin(a0)};
    const Vector3Type t1{radius_top * std::cos(a1), hy,
                         radius_top * std::sin(a1)};
    detail_3d::push_quad(mesh, b0, b1, t1, t0);
    if (radius_top > 0.f)
      detail_3d::push_quad(mesh, {0, hy, 0}, t0, t1, t1);
    if (radius_bottom > 0.f)
      detail_3d::push_quad(mesh, {0, -hy, 0}, b1, b0, b0);
  }
  return mesh;
}

inline CpuMesh mesh_cone(float radius, float height, int slices) {
  return mesh_cylinder(0.f, radius, height, slices);
}

inline CpuMesh mesh_torus(float radius, float size, int rings, int slices) {
  CpuMesh mesh;
  rings = std::max(3, rings);
  slices = std::max(3, slices);
  const float major = radius - size;
  for (int ring = 0; ring < rings; ring++) {
    const float u0 = 2 * PI * ring / rings;
    const float u1 = 2 * PI * (ring + 1) / rings;
    for (int slice = 0; slice < slices; slice++) {
      const float v0 = 2 * PI * slice / slices;
      const float v1 = 2 * PI * (slice + 1) / slices;
      const auto pt = [&](float u, float v) {
        return Vector3Type{(major + size * std::cos(v)) * std::cos(u),
                           size * std::sin(v),
                           (major + size * std::cos(v)) * std::sin(u)};
      };
      const Vector3Type a = pt(u0, v0), b = pt(u1, v0), c = pt(u1, v1),
                        d = pt(u0, v1);
      const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
      mesh.vertices.insert(mesh.vertices.end(), {a, b, c, d});
      for (Vector3Type v : {a, b, c, d}) {
        const Vector3Type centre{major * std::cos(std::atan2(v.z, v.x)), 0,
                                 major * std::sin(std::atan2(v.z, v.x))};
        mesh.normals.push_back(detail_3d::v3_norm(detail_3d::v3_sub(v, centre)));
      }
      const float tu0 = static_cast<float>(ring) / rings;
      const float tu1 = static_cast<float>(ring + 1) / rings;
      const float tv0 = static_cast<float>(slice) / slices;
      const float tv1 = static_cast<float>(slice + 1) / slices;
      mesh.texcoords.insert(mesh.texcoords.end(),
                            {{tu0, tv0}, {tu1, tv0}, {tu1, tv1}, {tu0, tv1}});
      mesh.indices.insert(mesh.indices.end(),
                          {base, base + 1, base + 2, base, base + 2, base + 3});
    }
  }
  return mesh;
}

// Heightmap from grayscale image luminance; size.y scales heights 0..1.
inline CpuMesh mesh_heightmap(const std::vector<std::uint8_t> &gray, int width,
                              int height, Vector3Type size) {
  CpuMesh mesh;
  if (width < 2 || height < 2 ||
      gray.size() < static_cast<std::size_t>(width) *
                        static_cast<std::size_t>(height))
    return mesh;
  const auto h_at = [&](int x, int y) {
    x = std::clamp(x, 0, width - 1);
    y = std::clamp(y, 0, height - 1);
    return gray[static_cast<std::size_t>(y) * width + x] / 255.f * size.y;
  };
  for (int y = 0; y < height - 1; y++)
    for (int x = 0; x < width - 1; x++) {
      const float x0 = -size.x / 2 + size.x * x / (width - 1);
      const float x1 = -size.x / 2 + size.x * (x + 1) / (width - 1);
      const float z0 = -size.z / 2 + size.z * y / (height - 1);
      const float z1 = -size.z / 2 + size.z * (y + 1) / (height - 1);
      detail_3d::push_quad(mesh, {x0, h_at(x, y + 1), z1},
                           {x1, h_at(x + 1, y + 1), z1},
                           {x1, h_at(x + 1, y), z0}, {x0, h_at(x, y), z0});
    }
  return mesh;
}

inline BoundingBoxType mesh_bounds(const CpuMesh &mesh) {
  BoundingBoxType box{{0, 0, 0}, {0, 0, 0}};
  if (mesh.vertices.empty())
    return box;
  box.min = box.max = mesh.vertices[0];
  for (const auto &v : mesh.vertices) {
    box.min.x = std::min(box.min.x, v.x);
    box.min.y = std::min(box.min.y, v.y);
    box.min.z = std::min(box.min.z, v.z);
    box.max.x = std::max(box.max.x, v.x);
    box.max.y = std::max(box.max.y, v.y);
    box.max.z = std::max(box.max.z, v.z);
  }
  return box;
}

// Map a mesh's 0..1 texcoords into one rectangle of a texture, in place.
// The rectangle is in texture pixels with y measured from the top, the
// same convention as the 2D atlas and billboard source rectangles, so an
// atlas region can go straight onto a cube. Existing coordinates are read
// as region-local: call this once, before upload_mesh(), on geometry whose
// UVs still span the texture (every builder above produces those). A
// negative width or height flips that axis. Returns false and changes
// nothing for a texture with no area, a zero-sized region, or a mesh with
// no texcoords, because silently collapsing every UV onto one texel would
// look like a shading bug rather than a bad rectangle.
inline bool remap_texcoords(CpuMesh &mesh, RectangleType region,
                            Vector2Type texture_size) {
  if (mesh.texcoords.empty() || texture_size.x <= 0.f ||
      texture_size.y <= 0.f || region.width == 0.f || region.height == 0.f ||
      !std::isfinite(region.x) || !std::isfinite(region.y) ||
      !std::isfinite(region.width) || !std::isfinite(region.height) ||
      !std::isfinite(texture_size.x) || !std::isfinite(texture_size.y))
    return false;
  for (Vector2Type &uv : mesh.texcoords)
    uv = {(region.x + uv.x * region.width) / texture_size.x,
          (region.y + uv.y * region.height) / texture_size.y};
  return true;
}

#ifdef AFTER_HOURS_USE_RAYLIB
using Camera3D = raylib::Camera3D;
#else
struct Camera3D {
  Vector3Type position;
  Vector3Type target;
  Vector3Type up;
  float fovy;
  int projection; // 0 = perspective, 1 = orthographic
};
#endif

namespace detail_lowlevel {
// The shadow matrices a 3D scope replaced, so ending it hands the 2D
// caller its own state back instead of a look-at matrix.
inline std::vector<std::pair<MatrixType, MatrixType>> &saved_3d_matrices() {
  static std::vector<std::pair<MatrixType, MatrixType>> saved;
  return saved;
}
inline void sync_begin_3d(const Camera3D &cam, float aspect) {
  State &st = state();
  saved_3d_matrices().push_back(
      {st.projection[st.proj_i], st.modelview[st.mv_i]});
  st.projection[st.proj_i] =
      cam.projection == camera::PERSPECTIVE
          ? matrix_perspective(cam.fovy * DEG2RAD, aspect, st.clip_near,
                               st.clip_far)
          : matrix_ortho(-cam.fovy * aspect / 2, cam.fovy * aspect / 2,
                         -cam.fovy / 2, cam.fovy / 2, st.clip_near,
                         st.clip_far);
  st.modelview[st.mv_i] = matrix_look_at(cam.position, cam.target, cam.up);
}
inline void sync_end_3d() {
  if (saved_3d_matrices().empty())
    return;
  State &st = state();
  st.projection[st.proj_i] = saved_3d_matrices().back().first;
  st.modelview[st.mv_i] = saved_3d_matrices().back().second;
  saved_3d_matrices().pop_back();
}
} // namespace detail_lowlevel

namespace detail_3d {
// Camera basis: forward (toward target), right, up. Matches the sokol
// projection and raylib's view construction.
struct CamBasis {
  Vector3Type forward, right, up;
  bool valid = false;
};
inline CamBasis cam_basis(const Camera3D &cam) {
  CamBasis b;
  b.forward = v3_norm(v3_sub(cam.target, cam.position));
  b.right = v3_norm(v3_cross(b.forward, cam.up));
  b.up = v3_cross(b.right, b.forward);
  b.valid = v3_len(b.forward) > 0.f && v3_len(b.right) > 0.f;
  return b;
}
} // namespace detail_3d

} // namespace afterhours

#ifdef AFTER_HOURS_USE_RAYLIB
#include "backends/raylib/drawing_helpers_3d.h"
#elif defined(AFTER_HOURS_SOKOL)
#include "backends/sokol/drawing_helpers_3d.h"
#elif defined(AFTER_HOURS_USE_PSX)
#include "backends/psx/drawing_helpers_3d.h"
#else
#include "backends/none/drawing_helpers_3d.h"
#endif

namespace afterhours {

// --- Ray collisions (backend-free math; raylib parity pinned by tests) ---

inline RayCollisionType get_ray_collision_sphere(RayType ray,
                                                 Vector3Type center,
                                                 float radius) {
  RayCollisionType out;
  const Vector3Type oc = detail_3d::v3_sub(ray.position, center);
  const float b = detail_3d::v3_dot(oc, ray.direction);
  const float c = detail_3d::v3_dot(oc, oc) - radius * radius;
  const float disc = b * b - c;
  if (disc < 0.f)
    return out;
  const float sqrt_disc = std::sqrt(disc);
  float t = -b - sqrt_disc;
  if (t < 0.f)
    t = -b + sqrt_disc;
  if (t < 0.f)
    return out;
  out.hit = true;
  out.distance = t;
  out.point = detail_3d::v3_add(ray.position,
                                detail_3d::v3_scale(ray.direction, t));
  out.normal = detail_3d::v3_norm(detail_3d::v3_sub(out.point, center));
  return out;
}

inline RayCollisionType get_ray_collision_box(RayType ray, BoundingBoxType box) {
  RayCollisionType out;
  float tmin = 0.f, tmax = 1e30f;
  int axis = -1;
  float sign = 1.f;
  const float o[3] = {ray.position.x, ray.position.y, ray.position.z};
  const float d[3] = {ray.direction.x, ray.direction.y, ray.direction.z};
  const float lo[3] = {box.min.x, box.min.y, box.min.z};
  const float hi[3] = {box.max.x, box.max.y, box.max.z};
  for (int i = 0; i < 3; i++) {
    if (std::abs(d[i]) < 1e-8f) {
      if (o[i] < lo[i] || o[i] > hi[i])
        return out;
      continue;
    }
    float t1 = (lo[i] - o[i]) / d[i];
    float t2 = (hi[i] - o[i]) / d[i];
    float s = -1.f;
    if (t1 > t2) {
      std::swap(t1, t2);
      s = 1.f;
    }
    if (t1 > tmin) {
      tmin = t1;
      axis = i;
      sign = s;
    }
    tmax = std::min(tmax, t2);
    if (tmin > tmax)
      return out;
  }
  out.hit = true;
  out.distance = tmin;
  out.point = detail_3d::v3_add(ray.position,
                                detail_3d::v3_scale(ray.direction, tmin));
  out.normal = {0, 0, 0};
  if (axis == 0)
    out.normal.x = sign;
  else if (axis == 1)
    out.normal.y = sign;
  else if (axis == 2)
    out.normal.z = sign;
  return out;
}

inline RayCollisionType get_ray_collision_triangle(RayType ray, Vector3Type p1,
                                                   Vector3Type p2,
                                                   Vector3Type p3) {
  RayCollisionType out;
  const Vector3Type e1 = detail_3d::v3_sub(p2, p1);
  const Vector3Type e2 = detail_3d::v3_sub(p3, p1);
  const Vector3Type pv = detail_3d::v3_cross(ray.direction, e2);
  const float det = detail_3d::v3_dot(e1, pv);
  if (std::abs(det) < 1e-8f)
    return out;
  const float inv = 1.f / det;
  const Vector3Type tv = detail_3d::v3_sub(ray.position, p1);
  const float u = detail_3d::v3_dot(tv, pv) * inv;
  if (u < 0.f || u > 1.f)
    return out;
  const Vector3Type qv = detail_3d::v3_cross(tv, e1);
  const float v = detail_3d::v3_dot(ray.direction, qv) * inv;
  if (v < 0.f || u + v > 1.f)
    return out;
  const float t = detail_3d::v3_dot(e2, qv) * inv;
  if (t < 0.f)
    return out;
  out.hit = true;
  out.distance = t;
  out.point = detail_3d::v3_add(ray.position,
                                detail_3d::v3_scale(ray.direction, t));
  out.normal = detail_3d::v3_norm(detail_3d::v3_cross(e1, e2));
  if (detail_3d::v3_dot(out.normal, ray.direction) > 0.f)
    out.normal = detail_3d::v3_scale(out.normal, -1.f);
  return out;
}

inline RayCollisionType get_ray_collision_quad(RayType ray, Vector3Type p1,
                                               Vector3Type p2, Vector3Type p3,
                                               Vector3Type p4) {
  RayCollisionType hit = get_ray_collision_triangle(ray, p1, p2, p3);
  if (hit.hit)
    return hit;
  return get_ray_collision_triangle(ray, p1, p3, p4);
}

inline RayCollisionType get_ray_collision_mesh(RayType ray, const CpuMesh &mesh,
                                               MatrixType transform) {
  RayCollisionType best;
  for (int t = 0; t < mesh.triangle_count(); t++) {
    const Vector3Type a = detail_3d::transform_point(
        transform, mesh.vertices[detail_3d::mesh_corner(mesh, t, 0)]);
    const Vector3Type b = detail_3d::transform_point(
        transform, mesh.vertices[detail_3d::mesh_corner(mesh, t, 1)]);
    const Vector3Type c = detail_3d::transform_point(
        transform, mesh.vertices[detail_3d::mesh_corner(mesh, t, 2)]);
    RayCollisionType hit = get_ray_collision_triangle(ray, a, b, c);
    if (hit.hit && (!best.hit || hit.distance < best.distance))
      best = hit;
  }
  return best;
}

// --- Projection ---

inline RayType get_screen_to_world_ray_ex(Vector2Type mouse, Camera3D camera,
                                          int width, int height) {
  RayType ray{camera.position, {0, 0, 0}};
  const auto basis = detail_3d::cam_basis(camera);
  if (!basis.valid || width <= 0 || height <= 0)
    return ray;
  const float aspect = static_cast<float>(width) / height;
  const float ndcx = mouse.x / width * 2.f - 1.f;
  const float ndcy = 1.f - mouse.y / height * 2.f;
  if (camera.projection == camera::PERSPECTIVE) {
    const float half_h = std::tan(camera.fovy * DEG2RAD * 0.5f);
    ray.direction = detail_3d::v3_norm(detail_3d::v3_add(
        basis.forward,
        detail_3d::v3_add(
            detail_3d::v3_scale(basis.right, ndcx * half_h * aspect),
            detail_3d::v3_scale(basis.up, ndcy * half_h))));
  } else {
    const float top = camera.fovy / 2.f;
    const float right = top * aspect;
    ray.position = detail_3d::v3_add(
        camera.position,
        detail_3d::v3_add(detail_3d::v3_scale(basis.right, ndcx * right),
                          detail_3d::v3_scale(basis.up, ndcy * top)));
    ray.direction = basis.forward;
  }
  return ray;
}

#if !defined(AFTER_HOURS_USE_NONE) && !defined(AFTER_HOURS_USE_PSX)
inline RayType get_screen_to_world_ray(Vector2Type mouse, Camera3D camera) {
  return get_screen_to_world_ray_ex(mouse, camera,
                                    graphics::get_screen_width(),
                                    graphics::get_screen_height());
}
#endif

inline Vector2Type get_world_to_screen_ex(Vector3Type position, Camera3D camera,
                                          int width, int height) {
  return get_world_to_screen(position, camera, width, height);
}

// --- Camera update (raylib rcamera semantics, backend-free) ---
// Input-driven: only on backends with live input (raylib/sokol).

#if !defined(AFTER_HOURS_USE_NONE) && !defined(AFTER_HOURS_USE_PSX)
inline void update_camera(Camera3D &cam, int mode) {
  using cam_ns = camera;
  if (mode == cam_ns::CUSTOM)
    return;
  // Mouse delta from successive positions (single active camera assumed,
  // as in raylib's UpdateCamera).
  const auto mouse_type = graphics::get_mouse_position();
  static Vector2Type last_mouse{mouse_type.x, mouse_type.y};
  const Vector2Type mouse_now{mouse_type.x, mouse_type.y};
  const Vector2Type delta{mouse_now.x - last_mouse.x,
                          mouse_now.y - last_mouse.y};
  last_mouse = mouse_now;
  const float wheel = graphics::get_mouse_wheel_move();
  const float rot_speed = 0.003f;
  const float move_speed = 5.f * graphics::get_frame_time();
  Vector3Type forward =
      detail_3d::v3_norm(detail_3d::v3_sub(cam.target, cam.position));
  Vector3Type right =
      detail_3d::v3_norm(detail_3d::v3_cross(forward, cam.up));
  const auto rotate = [&](Vector3Type vec, Vector3Type axis, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return detail_3d::v3_add(
        detail_3d::v3_add(detail_3d::v3_scale(vec, c),
                          detail_3d::v3_scale(
                              detail_3d::v3_cross(axis, vec), s)),
        detail_3d::v3_scale(axis,
                            detail_3d::v3_dot(axis, vec) * (1 - c)));
  };
  const auto planar_move = [&](Vector3Type &target_pos, Vector3Type &target_tgt) {
    Vector3Type fwd{forward.x, 0, forward.z};
    fwd = detail_3d::v3_norm(fwd);
    Vector3Type rgt{right.x, 0, right.z};
    rgt = detail_3d::v3_norm(rgt);
    Vector3Type move{0, 0, 0};
    if (graphics::is_key_down(keys::W))
      move = detail_3d::v3_add(move, fwd);
    if (graphics::is_key_down(keys::S))
      move = detail_3d::v3_sub(move, fwd);
    if (graphics::is_key_down(keys::D))
      move = detail_3d::v3_add(move, rgt);
    if (graphics::is_key_down(keys::A))
      move = detail_3d::v3_sub(move, rgt);
    move = detail_3d::v3_scale(move, move_speed);
    target_pos = detail_3d::v3_add(target_pos, move);
    target_tgt = detail_3d::v3_add(target_tgt, move);
  };

  if (mode == cam_ns::ORBITAL || mode == cam_ns::THIRD_PERSON) {
    Vector3Type offset = detail_3d::v3_sub(cam.position, cam.target);
    offset = rotate(offset, Vector3Type{0, 1, 0}, -delta.x * rot_speed);
    right = detail_3d::v3_norm(detail_3d::v3_cross(
        detail_3d::v3_norm(detail_3d::v3_scale(offset, -1.f)), cam.up));
    offset = rotate(offset, right, -delta.y * rot_speed);
    const float dist =
        std::max(0.1f, detail_3d::v3_len(offset) * (1.f - wheel * 0.1f));
    cam.position = detail_3d::v3_add(
        cam.target, detail_3d::v3_scale(detail_3d::v3_norm(offset), dist));
    if (mode == cam_ns::THIRD_PERSON) {
      forward = detail_3d::v3_norm(detail_3d::v3_sub(cam.target, cam.position));
      right = detail_3d::v3_norm(detail_3d::v3_cross(forward, cam.up));
      planar_move(cam.position, cam.target);
    }
    return;
  }

  // FREE / FIRST_PERSON: yaw about world up, pitch about right, clamped.
  forward = rotate(forward, Vector3Type{0, 1, 0}, -delta.x * rot_speed);
  right = detail_3d::v3_norm(detail_3d::v3_cross(forward, cam.up));
  Vector3Type pitched = rotate(forward, right, -delta.y * rot_speed);
  if (std::abs(pitched.y) < 0.99f)
    forward = pitched;
  cam.target = detail_3d::v3_add(cam.position, forward);
  if (mode == cam_ns::FREE) {
    Vector3Type move{0, 0, 0};
    if (graphics::is_key_down(keys::W))
      move = detail_3d::v3_add(move, forward);
    if (graphics::is_key_down(keys::S))
      move = detail_3d::v3_sub(move, forward);
    if (graphics::is_key_down(keys::D))
      move = detail_3d::v3_add(move, right);
    if (graphics::is_key_down(keys::A))
      move = detail_3d::v3_sub(move, right);
    if (graphics::is_key_down(keys::E))
      move.y += 1.f;
    if (graphics::is_key_down(keys::Q))
      move.y -= 1.f;
    move = detail_3d::v3_add(
        detail_3d::v3_scale(move, move_speed),
        detail_3d::v3_scale(forward, wheel * move_speed * 4.f));
    cam.position = detail_3d::v3_add(cam.position, move);
    cam.target = detail_3d::v3_add(cam.position, forward);
  } else {
    planar_move(cam.position, cam.target);
  }
}
#endif // input-driven update_camera

// --- Composed 3D draws (backend primitives underneath) ---

inline void draw_cube_v(Vector3Type pos, Vector3Type size, Color c) {
  draw_cube(pos, size.x, size.y, size.z, c);
}

inline void draw_cube_wires_v(Vector3Type pos, Vector3Type size, Color c) {
  draw_cube_wires(pos, size.x, size.y, size.z, c);
}

inline void draw_grid(int slices, float spacing) {
  const float half = slices * spacing / 2.f;
  capture::record("grid", RectangleType{-half, -half, half * 2, half * 2},
                  Color{128, 128, 128, 255}, "");
  for (int i = 0; i <= slices; i++) {
    const float t = -half + i * spacing;
    const Color c = i == slices / 2 ? Color{200, 200, 200, 255}
                                    : Color{128, 128, 128, 255};
    draw_line_3d(Vector3Type{t, 0, -half}, Vector3Type{t, 0, half}, c);
    draw_line_3d(Vector3Type{-half, 0, t}, Vector3Type{half, 0, t}, c);
  }
}

inline void draw_bounding_box(BoundingBoxType box, Color c) {
  capture::record("bounding_box",
                  RectangleType{box.min.x, box.min.z, box.max.x - box.min.x,
                                box.max.z - box.min.z},
                  c, "");
  const Vector3Type p[8] = {
      {box.min.x, box.min.y, box.min.z}, {box.max.x, box.min.y, box.min.z},
      {box.max.x, box.max.y, box.min.z}, {box.min.x, box.max.y, box.min.z},
      {box.min.x, box.min.y, box.max.z}, {box.max.x, box.min.y, box.max.z},
      {box.max.x, box.max.y, box.max.z}, {box.min.x, box.max.y, box.max.z}};
  const int edges[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                            {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
  for (const auto &e : edges)
    draw_line_3d(p[e[0]], p[e[1]], c);
}

inline void draw_circle_3d(Vector3Type center, float radius,
                           Vector3Type rotation_axis, float rotation_angle,
                           Color c) {
  capture::record("circle_3d",
                  RectangleType{center.x - radius, center.z - radius,
                                radius * 2, radius * 2},
                  c, "");
  const Vector3Type axis = detail_3d::v3_norm(rotation_axis);
  Vector3Type u = detail_3d::v3_norm(detail_3d::v3_cross(
      axis, std::abs(axis.y) < 0.9f ? Vector3Type{0, 1, 0}
                                    : Vector3Type{1, 0, 0}));
  Vector3Type v = detail_3d::v3_cross(axis, u);
  const float rot = rotation_angle * DEG2RAD;
  const Vector3Type ru = detail_3d::v3_add(
      detail_3d::v3_scale(u, std::cos(rot)),
      detail_3d::v3_scale(v, std::sin(rot)));
  const Vector3Type rv = detail_3d::v3_add(
      detail_3d::v3_scale(u, -std::sin(rot)),
      detail_3d::v3_scale(v, std::cos(rot)));
  constexpr int SEGMENTS = 32;
  Vector3Type prev = detail_3d::v3_add(center, detail_3d::v3_scale(ru, radius));
  for (int i = 1; i <= SEGMENTS; i++) {
    const float a = 2 * PI * i / SEGMENTS;
    const Vector3Type cur = detail_3d::v3_add(
        center, detail_3d::v3_add(detail_3d::v3_scale(ru, std::cos(a) * radius),
                                  detail_3d::v3_scale(rv, std::sin(a) * radius)));
    draw_line_3d(prev, cur, c);
    prev = cur;
  }
}

namespace detail_3d {
// One immediate textured draw of CPU geometry, supplied per backend: raylib
// streams it through its render batch, sokol binds the texture view/sampler
// to sokol-gl the way its billboard path already does, and none/PSX only
// account for it. Keeping the cube and quad on this path means a per-frame
// call uploads no mesh and owns nothing it could leak. False means the
// texture or geometry was not drawable, so the caller records nothing.
bool draw_textured_cpu_mesh(const CpuMesh &mesh, TextureType texture,
                            MatrixType transform, Color tint);

inline bool repeats_usable(Vector2Type repeats) {
  return repeats.x > 0.f && repeats.y > 0.f && std::isfinite(repeats.x) &&
         std::isfinite(repeats.y);
}
inline void tile_texcoords(CpuMesh &mesh, Vector2Type repeats) {
  for (Vector2Type &uv : mesh.texcoords)
    uv = {uv.x * repeats.x, uv.y * repeats.y};
}
} // namespace detail_3d

// Textured cube and quad, the mailboy half of this gap. UVs run past 1 when
// repeats is above 1, so tiling also needs the caller to opt the texture
// into wrapping with set_texture_wrap(texture, TEXTURE_WRAP_REPEAT): these
// draws deliberately don't change texture state behind the caller's back,
// since the same texture may be clamped everywhere else it's drawn.
// Neither call takes ownership of the texture.
inline void draw_textured_cube(TextureType texture, Vector3Type position,
                               float width, float height, float length,
                               Color tint,
                               Vector2Type repeats = {1.f, 1.f}) {
  if (!detail_3d::repeats_usable(repeats) || width == 0.f || height == 0.f ||
      length == 0.f)
    return;
  CpuMesh cube = mesh_cube(width, height, length);
  detail_3d::tile_texcoords(cube, repeats);
  if (detail_3d::draw_textured_cpu_mesh(
          cube, texture,
          matrix_translate(position.x, position.y, position.z), tint))
    capture::record("textured_cube",
                    RectangleType{position.x - width / 2,
                                  position.z - length / 2, width, length},
                    tint, "");
}

// Corners in order around the quad, starting bottom-left as seen from the
// side the texture should face. This is the mesh spelling of the low-level
// quad, whose first corner is the image's top-left, so it delegates there
// rather than emitting a second quad. Repeats have no default: without
// them a call can't say which corner convention it meant, and the
// low-level spelling owns that call.
inline void draw_textured_quad_3d(TextureType texture, Vector3Type a,
                                  Vector3Type b, Vector3Type c, Vector3Type d,
                                  Color tint, Vector2Type repeats) {
  if (!detail_3d::repeats_usable(repeats))
    return;
  draw_textured_quad_3d(texture, d, a, b, c, tint, repeats.x, repeats.y);
}
struct ScopedMode3D {
  explicit ScopedMode3D(Camera3D &cam) { begin_3d(cam); }
  ~ScopedMode3D() { end_3d(); }
  ScopedMode3D(const ScopedMode3D &) = delete;
  ScopedMode3D &operator=(const ScopedMode3D &) = delete;
};

// A first-person view model: the hand and the held stone drawn after the
// world, with depth of their own.
//
// The order is the whole feature. Pending immediate vertices flush first,
// then depth clears while the colour stays, then the view model's own
// camera begins. Within the pass depth behaves normally, so fingers still
// occlude the stone and leather drawn before cloth doesn't win by accident;
// what the model can't do is lose to a wall, however close that wall is.
// Draw material groups in any order you like inside, but a group that goes
// through its own shader still needs its batch flushed before the next, the
// same as anywhere else -- this pass flushes once, at the boundary.
//
// Returns false where the backend can't clear depth mid-pass, which today
// is sokol. The camera still begins, so the call stays balanced and the
// model draws, but it shares the world's depth and the caller gets to know
// that rather than finding out from a screenshot. Clear depth yourself
// with clear_depth() when you don't want a second camera.
inline bool begin_view_model(Camera3D &cam) {
  const bool independent = detail_lowlevel::backend_clear_depth();
  begin_3d(cam);
  capture::record("view_model", RectangleType{cam.position.x, cam.position.z, 0, 0},
                  Color{255, 255, 255, 255}, independent ? "depth" : "shared");
  return independent;
}

inline void end_view_model() { end_3d(); }

struct ScopedViewModel {
  bool independent_depth;
  explicit ScopedViewModel(Camera3D &cam)
      : independent_depth(begin_view_model(cam)) {}
  ~ScopedViewModel() { end_view_model(); }
  ScopedViewModel(const ScopedViewModel &) = delete;
  ScopedViewModel &operator=(const ScopedViewModel &) = delete;
};

} // namespace afterhours
