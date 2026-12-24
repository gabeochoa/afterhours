#pragma once

// Ray hits carrying a surface material, over shapes and a heightfield.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <span>

#include "../drawing_helpers_3d.h"
#include "indexed_grid.h"
#include "math3d.h"

namespace afterhours {

using MaterialID = std::uint32_t;
inline constexpr MaterialID NO_MATERIAL = 0; // games own the rest

struct SurfaceHit {
  RayCollisionType collision;
  MaterialID material = NO_MATERIAL;
  int shape_index = -1; // -1 for the heightfield
  bool from_heightfield = false;

  [[nodiscard]] explicit operator bool() const { return collision.hit; }
};

struct CollisionShape {
  enum struct Kind { BOX, SPHERE, MESH };

  Kind kind = Kind::BOX;
  MaterialID material = NO_MATERIAL;
  BoundingBoxType box{};
  Vector3Type center{};
  float radius = 0.f;
  const CpuMesh *mesh = nullptr; // borrowed; the caller keeps it alive
  MatrixType transform = matrix_identity();

  static CollisionShape make_box(BoundingBoxType box, MaterialID m) {
    return {.kind = Kind::BOX, .material = m, .box = box};
  }
  static CollisionShape make_sphere(Vector3Type c, float r, MaterialID m) {
    return {.kind = Kind::SPHERE, .material = m, .center = c, .radius = r};
  }
  static CollisionShape make_mesh(const CpuMesh &mesh, MatrixType xform,
                                  MaterialID m) {
    return {.kind = Kind::MESH, .material = m, .mesh = &mesh,
            .transform = xform};
  }

  [[nodiscard]] RayCollisionType raycast(RayType ray) const {
    switch (kind) {
    case Kind::BOX: return get_ray_collision_box(ray, box);
    case Kind::SPHERE: return get_ray_collision_sphere(ray, center, radius);
    case Kind::MESH:
      return mesh ? get_ray_collision_mesh(ray, *mesh, transform)
                  : RayCollisionType{};
    }
    return {};
  }
};

// Material precedence: grid cell, then callback, then default.
struct HeightfieldSurface {
  std::function<float(float x, float z)> height;
  IndexedGrid<MaterialID> materials;
  std::function<MaterialID(float x, float z)> material_at;
  MaterialID default_material = NO_MATERIAL;
  // X and Z bound the march. Y is ignored, since the callback owns height.
  BoundingBoxType bounds{{-50.f, 0.f, -50.f}, {50.f, 0.f, 50.f}};
  float step = 0.5f; // march step; smaller catches narrower ridges

  [[nodiscard]] MaterialID material(float x, float z) const {
    if (auto cell = materials.sample(x, z)) return *cell;
    const MaterialID answered = material_at ? material_at(x, z) : NO_MATERIAL;
    return answered != NO_MATERIAL ? answered : default_material;
  }

  // A ray starting underground hits nothing.
  [[nodiscard]] SurfaceHit
  raycast(RayType ray,
          float max_distance = std::numeric_limits<float>::max()) const {
    SurfaceHit out;
    if (!height || vector3_length(ray.direction) == 0.f) return out;
    const auto finish = [&](float distance) {
      const Vector3Type point =
          vector3_add(ray.position, vector3_scale(ray.direction, distance));
      out.collision = {true, distance, point, normal(point.x, point.z)};
      out.material = material(point.x, point.z);
      out.from_heightfield = true;
      return out;
    };

    // Bound the march to the X/Z slab, or an upward ray never ends.
    float enter = 0.f, leave = max_distance;
    const float origin[2] = {ray.position.x, ray.position.z};
    const float direction[2] = {ray.direction.x, ray.direction.z};
    const float lo[2] = {bounds.min.x, bounds.min.z};
    const float hi[2] = {bounds.max.x, bounds.max.z};
    for (int i = 0; i < 2; i++) {
      if (std::abs(direction[i]) < 1e-8f) {
        if (origin[i] < lo[i] || origin[i] > hi[i]) return out;
        continue;
      }
      float a = (lo[i] - origin[i]) / direction[i];
      float b = (hi[i] - origin[i]) / direction[i];
      if (a > b) std::swap(a, b);
      enter = std::max(enter, a);
      leave = std::min(leave, b);
    }
    if (enter > leave) return out;

    if (leave == max_distance &&
        std::abs(ray.direction.x) < 1e-8f &&
        std::abs(ray.direction.z) < 1e-8f) {
      // Vertical: height never changes, so solve directly.
      const float gap = ray.position.y - height(ray.position.x, ray.position.z);
      if (gap < 0.f || ray.direction.y >= 0.f) return out;
      const float distance = gap / -ray.direction.y;
      return distance <= max_distance ? finish(distance) : out;
    }

    const auto above = [&](float t) {
      const Vector3Type p =
          vector3_add(ray.position, vector3_scale(ray.direction, t));
      return p.y - height(p.x, p.z);
    };
    float previous_t = enter, previous_above = above(enter);
    if (previous_above < 0.f) return out; // entered underground
    const float stride = std::max(step, 0.01f);
    for (float t = std::min(enter + stride, leave);; t = std::min(t + stride, leave)) {
      const float here = above(t);
      if (here <= 0.f && previous_above > 0.f) {
        float a = previous_t, b = t;
        for (int i = 0; i < 24; i++) {
          const float mid = (a + b) * 0.5f;
          (above(mid) > 0.f ? a : b) = mid;
        }
        return finish((a + b) * 0.5f);
      }
      if (t >= leave) break;
      previous_t = t;
      previous_above = here;
    }
    return out;
  }

  [[nodiscard]] Vector3Type normal(float x, float z) const {
    const float e = 0.1f;
    const float dx = (height(x + e, z) - height(x - e, z)) / (2.f * e);
    const float dz = (height(x, z + e) - height(x, z - e)) / (2.f * e);
    return vector3_normalize({-dx, 1.f, -dz});
  }
};

// Nearest hit; direction must be a unit vector (world-unit distances).
inline SurfaceHit
raycast_surface(RayType ray, std::span<const CollisionShape> shapes,
                const HeightfieldSurface *heightfield = nullptr,
                float max_distance = std::numeric_limits<float>::max()) {
  SurfaceHit best;
  for (size_t i = 0; i < shapes.size(); i++) {
    const RayCollisionType hit = shapes[i].raycast(ray);
    if (hit.hit && hit.distance <= max_distance &&
        (!best || hit.distance < best.collision.distance))
      best = {hit, shapes[i].material, static_cast<int>(i), false};
  }
  if (heightfield) {
    const float limit =
        best ? std::min(max_distance, best.collision.distance) : max_distance;
    const SurfaceHit ground = heightfield->raycast(ray, limit);
    if (ground && (!best || ground.collision.distance < best.collision.distance))
      best = ground;
  }
  return best;
}

} // namespace afterhours
