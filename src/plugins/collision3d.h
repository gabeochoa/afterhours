#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "../developer.h"

// collision3d: a static-shape world (AABB / sphere / Y-capsule / heightfield).
//
// Semantics, uniformly across raycast and overlap queries:
// - A heightfield is SOLID BELOW its surface: (x, y, z) inside its XZ bounds
//   is solid iff y <= sample(x, z). Overlaps and raycasts use that one rule.
// - Heightfield answers are sampled, not exact: overlap grids and raycast
//   marching sample the surface at an XZ spacing of at most
//   kHeightfieldSampleStep (0.25), capped at 65 grid points per axis /
//   8192 march steps, so the spacing grows past 0.25 on wider footprints.
//   A peak narrower than the effective spacing can be missed. AABB, sphere
//   and capsule queries are exact.
// - Inside-origin raycast policy (every shape): an origin inside or on a
//   shape reports that shape at t = 0, point = origin, normal = -dir.
//   Outside origins report the nearest entry surface in front of the ray.
namespace afterhours::collision3d {

inline constexpr float kHeightfieldSampleStep = 0.25f;
inline constexpr int kHeightfieldMaxGridPoints = 65;
inline constexpr int kHeightfieldMaxRaySteps = 8192;

inline Vector3Type closest_on_segment(Vector3Type p, Vector3Type a, Vector3Type b) {
  float abx = b.x - a.x, aby = b.y - a.y, abz = b.z - a.z;
  float d = abx * abx + aby * aby + abz * abz;
  float t = d > 1e-12f ? std::clamp(((p.x - a.x) * abx + (p.y - a.y) * aby + (p.z - a.z) * abz) / d, 0.f, 1.f) : 0.f;
  return {a.x + abx * t, a.y + aby * t, a.z + abz * t};
}

using MaterialId = int;
constexpr MaterialId NO_MATERIAL = -1;

struct AABB { Vector3Type min{}, max{}; MaterialId material = 0; };
struct Sphere { Vector3Type center{}; float radius = 0.5f; MaterialId material = 0; };
struct Capsule { Vector3Type center{}; float radius = 0.5f; float half_height = 0.5f; MaterialId material = 0; };
struct Heightfield {
  std::function<float(float, float)> sample;
  float min_x = -1e4f, max_x = 1e4f, min_z = -1e4f, max_z = 1e4f;
  MaterialId material = 0;
};

enum class Kind { AABB, Sphere, Capsule, Heightfield };

struct World {
  std::vector<AABB> aabbs;
  std::vector<Sphere> spheres;
  std::vector<Capsule> capsules;
  std::vector<Heightfield> heightfields;
  void add(AABB s) { aabbs.push_back(s); }
  void add(Sphere s) { spheres.push_back(s); }
  void add(Capsule s) { capsules.push_back(s); }
  void add(Heightfield s) { heightfields.push_back(std::move(s)); }
  void clear() { aabbs.clear(); spheres.clear(); capsules.clear(); heightfields.clear(); }
  [[nodiscard]] bool empty() const {
    return aabbs.empty() && spheres.empty() && capsules.empty() && heightfields.empty();
  }
};

struct Hit {
  float t = 0;
  Vector3Type point{}, normal{};
  MaterialId material = NO_MATERIAL;
  Kind kind = Kind::AABB;
  int index = -1;
};

struct Overlap { Kind kind; int index; MaterialId material; };

namespace detail {
// d is unit length (raycast normalizes it). Inside policy: t = 0, n = -d.
inline bool ray_aabb(Vector3Type o, Vector3Type d, const AABB &b, float &t_out, Vector3Type &n_out) {
  if (o.x >= b.min.x && o.x <= b.max.x && o.y >= b.min.y && o.y <= b.max.y && o.z >= b.min.z && o.z <= b.max.z) {
    t_out = 0.f;
    n_out = {-d.x, -d.y, -d.z};
    return true;
  }
  float tmin = 0.f, tmax = std::numeric_limits<float>::max();
  Vector3Type n{0, 0, 0};
  const float oa[3] = {o.x, o.y, o.z}, da[3] = {d.x, d.y, d.z};
  const float mn[3] = {b.min.x, b.min.y, b.min.z}, mx[3] = {b.max.x, b.max.y, b.max.z};
  for (int i = 0; i < 3; i++) {
    if (std::fabs(da[i]) < 1e-8f) {
      if (oa[i] < mn[i] || oa[i] > mx[i]) return false;
    } else {
      float inv = 1.f / da[i], t1 = (mn[i] - oa[i]) * inv, t2 = (mx[i] - oa[i]) * inv;
      Vector3Type face{0, 0, 0};
      if (i == 0) face.x = da[i] > 0 ? -1.f : 1.f;
      if (i == 1) face.y = da[i] > 0 ? -1.f : 1.f;
      if (i == 2) face.z = da[i] > 0 ? -1.f : 1.f;
      if (t1 > t2) std::swap(t1, t2);
      if (t1 > tmin) { tmin = t1; n = face; }
      tmax = std::min(tmax, t2);
      if (tmin > tmax) return false;
    }
  }
  if (tmax < 0.f) return false;
  t_out = tmin;
  n_out = n;
  return true;
}

inline bool ray_sphere(Vector3Type o, Vector3Type d, Vector3Type c, float r, float &t_out, Vector3Type &n_out) {
  float ocx = o.x - c.x, ocy = o.y - c.y, ocz = o.z - c.z;
  float cc = ocx * ocx + ocy * ocy + ocz * ocz - r * r;
  if (cc <= 0.f) { // inside or on: inside policy, never the exit root
    t_out = 0.f;
    n_out = {-d.x, -d.y, -d.z};
    return true;
  }
  float b = ocx * d.x + ocy * d.y + ocz * d.z, disc = b * b - cc;
  if (disc < 0) return false;
  float t = -b - std::sqrt(disc);
  if (t < 0) return false;
  t_out = t;
  float nx = o.x + d.x * t - c.x, ny = o.y + d.y * t - c.y, nz = o.z + d.z * t - c.z;
  float l = std::sqrt(nx * nx + ny * ny + nz * nz);
  n_out = l > 1e-8f ? Vector3Type{nx * (1.f / l), ny * (1.f / l), nz * (1.f / l)} : Vector3Type{0, 0, 0};
  return true;
}

inline Vector3Type capsule_a(const Capsule &c) { return {c.center.x, c.center.y - c.half_height, c.center.z}; }

inline Vector3Type capsule_b(const Capsule &c) { return {c.center.x, c.center.y + c.half_height, c.center.z}; }

inline Vector3Type closest_point_aabb(Vector3Type p, const AABB &b) {
  return {std::clamp(p.x, b.min.x, b.max.x), std::clamp(p.y, b.min.y, b.max.y), std::clamp(p.z, b.min.z, b.max.z)};
}

inline bool point_in_aabb(Vector3Type p, const AABB &b) {
  return p.x >= b.min.x && p.x <= b.max.x && p.y >= b.min.y && p.y <= b.max.y && p.z >= b.min.z && p.z <= b.max.z;
}

inline float point_aabb_dist_sq(Vector3Type p, Vector3Type qmin, Vector3Type qmax) {
  float dx = p.x < qmin.x ? qmin.x - p.x : (p.x > qmax.x ? p.x - qmax.x : 0.f);
  float dy = p.y < qmin.y ? qmin.y - p.y : (p.y > qmax.y ? p.y - qmax.y : 0.f);
  float dz = p.z < qmin.z ? qmin.z - p.z : (p.z > qmax.z ? p.z - qmax.z : 0.f);
  return dx * dx + dy * dy + dz * dz;
}

// Exact squared distance between segment ab and an AABB. The squared
// point-to-box distance along the segment is piecewise quadratic in t, with
// breakpoints where the segment crosses a box slab plane; on each piece the
// minimum is the clamped quadratic vertex. Checking every piece's vertex
// and the breakpoints gives the exact minimum (no expanded-box shortcut,
// which over-reports near box corners/edges).
inline float segment_aabb_dist_sq(Vector3Type a, Vector3Type b, Vector3Type qmin, Vector3Type qmax) {
  const float pa[3] = {a.x, a.y, a.z};
  const float da[3] = {b.x - a.x, b.y - a.y, b.z - a.z};
  const float mn[3] = {qmin.x, qmin.y, qmin.z}, mx[3] = {qmax.x, qmax.y, qmax.z};
  auto at = [&](float t) {
    return point_aabb_dist_sq({a.x + da[0] * t, a.y + da[1] * t, a.z + da[2] * t}, qmin, qmax);
  };
  float ts[8] = {0.f, 1.f};
  int n = 2;
  for (int i = 0; i < 3; i++) {
    if (std::fabs(da[i]) < 1e-12f) continue;
    for (float plane : {mn[i], mx[i]}) {
      float t = (plane - pa[i]) / da[i];
      if (t > 0.f && t < 1.f) ts[n++] = t;
    }
  }
  std::sort(ts, ts + n);
  float best = std::min(at(0.f), at(1.f));
  for (int k = 0; k < n; k++) best = std::min(best, at(ts[k]));
  for (int k = 0; k + 1 < n; k++) {
    float lo = ts[k], hi = ts[k + 1];
    if (hi - lo < 1e-12f) continue;
    float mid = (lo + hi) * 0.5f;
    float A = 0.f, B = 0.f;
    for (int i = 0; i < 3; i++) {
      float p = pa[i] + da[i] * mid;
      if (p < mn[i]) { A += da[i] * da[i]; B += -2.f * da[i] * (mn[i] - pa[i]); }
      else if (p > mx[i]) { A += da[i] * da[i]; B += 2.f * da[i] * (pa[i] - mx[i]); }
    }
    if (A <= 1e-12f) continue;
    best = std::min(best, at(std::clamp(-B / (2.f * A), lo, hi)));
  }
  return best;
}

// Grid points over [lo, hi] at kHeightfieldSampleStep spacing, endpoints
// included, capped at kHeightfieldMaxGridPoints points (spacing then grows).
inline int hf_grid_intervals(float lo, float hi) {
  if (hi - lo < 1e-12f) return 0;
  int intervals = (int)std::ceil((hi - lo) / kHeightfieldSampleStep);
  return std::clamp(intervals, 1, kHeightfieldMaxGridPoints - 1);
}

// Highest sampled surface over a footprint rectangle (already clipped to
// the heightfield bounds by the caller).
inline float hf_max_over_rect(const Heightfield &h, float x0, float x1, float z0, float z1) {
  int nx = hf_grid_intervals(x0, x1), nz = hf_grid_intervals(z0, z1);
  float best = -std::numeric_limits<float>::max();
  for (int i = 0; i <= nx; i++) {
    float x = nx == 0 ? x0 : x0 + (x1 - x0) * (float)i / (float)nx;
    for (int j = 0; j <= nz; j++) {
      float z = nz == 0 ? z0 : z0 + (z1 - z0) * (float)j / (float)nz;
      best = std::max(best, h.sample(x, z));
    }
  }
  return best;
}

inline Vector3Type hf_normal(const Heightfield &h, float x, float z) {
  float e = 0.1f;
  float dx = h.sample(x + e, z) - h.sample(x - e, z);
  float dz = h.sample(x, z + e) - h.sample(x, z - e);
  float vx = -dx / (2 * e), vy = 1.f, vz = -dz / (2 * e);
  float l = std::sqrt(vx * vx + vy * vy + vz * vz);
  return l > 1e-8f ? Vector3Type{vx * (1.f / l), vy * (1.f / l), vz * (1.f / l)} : Vector3Type{0, 0, 0};
}
}

inline std::optional<Hit> raycast(const World &w, Vector3Type origin, Vector3Type dir, float max_dist = 1e4f) {
  float dl = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
  if (dl < 1e-8f || max_dist < 0) return std::nullopt;
  Vector3Type d{dir.x * (1.f / dl), dir.y * (1.f / dl), dir.z * (1.f / dl)};
  std::optional<Hit> best;
  auto consider = [&](float t, Vector3Type n, MaterialId m, Kind k, int idx) {
    if (t < 0 || t > max_dist) return;
    if (!best || t < best->t) {
      float nl = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
      Vector3Type nn = nl > 1e-8f ? Vector3Type{n.x * (1.f / nl), n.y * (1.f / nl), n.z * (1.f / nl)} : Vector3Type{0, 0, 0};
      best = Hit{t, {origin.x + d.x * t, origin.y + d.y * t, origin.z + d.z * t}, nn, m, k, idx};
    }
  };
  for (int i = 0; i < (int)w.aabbs.size(); i++) {
    float t; Vector3Type n;
    if (detail::ray_aabb(origin, d, w.aabbs[i], t, n)) consider(t, n, w.aabbs[i].material, Kind::AABB, i);
  }
  for (int i = 0; i < (int)w.spheres.size(); i++) {
    float t; Vector3Type n;
    if (detail::ray_sphere(origin, d, w.spheres[i].center, w.spheres[i].radius, t, n))
      consider(t, n, w.spheres[i].material, Kind::Sphere, i);
  }
  for (int i = 0; i < (int)w.capsules.size(); i++) {
    const Capsule &c = w.capsules[i];
    Vector3Type a = detail::capsule_a(c), b = detail::capsule_b(c);
    float t; Vector3Type n;
    Vector3Type cp = closest_on_segment(origin, a, b);
    float odx = origin.x - cp.x, ody = origin.y - cp.y, odz = origin.z - cp.z;
    if (odx * odx + ody * ody + odz * odz <= c.radius * c.radius) {
      consider(0.f, {-d.x, -d.y, -d.z}, c.material, Kind::Capsule, i); // inside policy
      continue;
    }
    if (detail::ray_sphere(origin, d, a, c.radius, t, n)) consider(t, n, c.material, Kind::Capsule, i);
    if (detail::ray_sphere(origin, d, b, c.radius, t, n)) consider(t, n, c.material, Kind::Capsule, i);
    Vector3Type oc{origin.x - c.center.x, 0, origin.z - c.center.z};
    Vector3Type dc{d.x, 0, d.z};
    float A = dc.x * dc.x + dc.z * dc.z;
    if (A > 1e-8f) {
      float B = oc.x * dc.x + oc.z * dc.z, C = oc.x * oc.x + oc.z * oc.z - c.radius * c.radius, disc = B * B - A * C;
      if (disc >= 0) {
        float tc = (-B - std::sqrt(disc)) / A;
        float y = origin.y + d.y * tc;
        if (tc >= 0 && y >= a.y && y <= b.y) {
          Vector3Type p{origin.x + d.x * tc, origin.y + d.y * tc, origin.z + d.z * tc};
          consider(tc, {p.x - c.center.x, 0, p.z - c.center.z}, c.material, Kind::Capsule, i);
        }
      }
    }
  }
  for (int i = 0; i < (int)w.heightfields.size(); i++) {
    const Heightfield &h = w.heightfields[i];
    if (!h.sample) continue;
    auto at = [&](float t) { return Vector3Type{origin.x + d.x * t, origin.y + d.y * t, origin.z + d.z * t}; };
    auto f_at = [&](float t) { Vector3Type p = at(t); return p.y - h.sample(p.x, p.z); };
    // Clip the ray to the XZ bounds (2D slab), so the march below scales
    // with the terrain footprint along the ray, not with max_dist.
    float t_enter = 0.f, t_exit = max_dist;
    Vector3Type entry_normal{0, 0, 0};
    bool clipped = true;
    const float oa[2] = {origin.x, origin.z}, da[2] = {d.x, d.z};
    const float mn[2] = {h.min_x, h.min_z}, mx[2] = {h.max_x, h.max_z};
    for (int ax = 0; ax < 2 && clipped; ax++) {
      if (std::fabs(da[ax]) < 1e-8f) {
        if (oa[ax] < mn[ax] || oa[ax] > mx[ax]) clipped = false;
      } else {
        float inv = 1.f / da[ax], t1 = (mn[ax] - oa[ax]) * inv, t2 = (mx[ax] - oa[ax]) * inv;
        float face = da[ax] > 0 ? -1.f : 1.f;
        if (t1 > t2) std::swap(t1, t2);
        if (t1 > t_enter) {
          t_enter = t1;
          entry_normal = ax == 0 ? Vector3Type{face, 0, 0} : Vector3Type{0, 0, face};
        }
        t_exit = std::min(t_exit, t2);
        if (t_enter > t_exit) clipped = false;
      }
    }
    if (!clipped || t_exit < 0.f) continue;
    float t0 = std::max(t_enter, 0.f), t1 = std::min(t_exit, max_dist);
    if (t0 > t1) continue;
    if (t0 == 0.f && f_at(0.f) <= 0.f) {
      consider(0.f, {-d.x, -d.y, -d.z}, h.material, Kind::Heightfield, i); // inside policy
      continue;
    }
    if (f_at(t0) <= 0.f) {
      // Entered the bounds already below the surface: the solid's side face.
      consider(t0, entry_normal, h.material, Kind::Heightfield, i);
      continue;
    }
    // March the clipped interval at kHeightfieldSampleStep XZ spacing
    // (capped at kHeightfieldMaxRaySteps; spacing grows past the cap).
    float xz_len = std::sqrt(d.x * d.x + d.z * d.z) * (t1 - t0);
    int steps = std::clamp((int)std::ceil(xz_len / kHeightfieldSampleStep), 1, kHeightfieldMaxRaySteps);
    float prev_t = t0;
    for (int s = 1; s <= steps; s++) {
      float t = t0 + (t1 - t0) * (float)s / (float)steps;
      if (f_at(t) <= 0.f) {
        float lo = prev_t, hi = t; // f(lo) > 0, f(hi) <= 0
        for (int it = 0; it < 24; it++) {
          float mid = (lo + hi) * 0.5f;
          if (f_at(mid) > 0.f) lo = mid; else hi = mid;
        }
        Vector3Type hp = at(hi);
        consider(hi, detail::hf_normal(h, hp.x, hp.z), h.material, Kind::Heightfield, i);
        break;
      }
      prev_t = t;
    }
  }
  return best;
}

inline std::vector<Overlap> overlap_aabb(const World &w, Vector3Type qmin, Vector3Type qmax) {
  std::vector<Overlap> out;
  for (int i = 0; i < (int)w.aabbs.size(); i++) {
    const AABB &b = w.aabbs[i];
    if (qmin.x <= b.max.x && qmax.x >= b.min.x && qmin.y <= b.max.y && qmax.y >= b.min.y && qmin.z <= b.max.z && qmax.z >= b.min.z)
      out.push_back({Kind::AABB, i, b.material});
  }
  for (int i = 0; i < (int)w.spheres.size(); i++) {
    const Sphere &s = w.spheres[i];
    Vector3Type cp = detail::closest_point_aabb(s.center, {qmin, qmax, 0});
    float dx = s.center.x - cp.x, dy = s.center.y - cp.y, dz = s.center.z - cp.z;
    if (dx * dx + dy * dy + dz * dz <= s.radius * s.radius) out.push_back({Kind::Sphere, i, s.material});
  }
  for (int i = 0; i < (int)w.capsules.size(); i++) {
    const Capsule &c = w.capsules[i];
    // Exact: capsule overlaps iff its axis segment comes within radius of
    // the box (segment-to-AABB distance, not a radius-expanded box test).
    float dist_sq = detail::segment_aabb_dist_sq(detail::capsule_a(c), detail::capsule_b(c), qmin, qmax);
    if (dist_sq <= c.radius * c.radius) out.push_back({Kind::Capsule, i, c.material});
  }
  for (int i = 0; i < (int)w.heightfields.size(); i++) {
    const Heightfield &h = w.heightfields[i];
    if (!h.sample || qmax.x < h.min_x || qmin.x > h.max_x || qmax.z < h.min_z || qmin.z > h.max_z) continue;
    // Solid below the surface: the box overlaps iff the surface somewhere
    // over the shared footprint reaches the box's bottom (sampled max).
    float x0 = std::max(qmin.x, h.min_x), x1 = std::min(qmax.x, h.max_x);
    float z0 = std::max(qmin.z, h.min_z), z1 = std::min(qmax.z, h.max_z);
    if (detail::hf_max_over_rect(h, x0, x1, z0, z1) >= qmin.y) out.push_back({Kind::Heightfield, i, h.material});
  }
  return out;
}

inline std::vector<Overlap> overlap_sphere(const World &w, Vector3Type center, float radius) {
  std::vector<Overlap> out;
  AABB q{{center.x - radius, center.y - radius, center.z - radius}, {center.x + radius, center.y + radius, center.z + radius}};
  for (int i = 0; i < (int)w.aabbs.size(); i++) {
    Vector3Type cp = detail::closest_point_aabb(center, w.aabbs[i]);
    float dx = center.x - cp.x, dy = center.y - cp.y, dz = center.z - cp.z;
    if (dx * dx + dy * dy + dz * dz <= radius * radius) out.push_back({Kind::AABB, i, w.aabbs[i].material});
  }
  for (int i = 0; i < (int)w.spheres.size(); i++) {
    float rr = radius + w.spheres[i].radius;
    float dx = center.x - w.spheres[i].center.x, dy = center.y - w.spheres[i].center.y, dz = center.z - w.spheres[i].center.z;
    if (dx * dx + dy * dy + dz * dz <= rr * rr) out.push_back({Kind::Sphere, i, w.spheres[i].material});
  }
  for (int i = 0; i < (int)w.capsules.size(); i++) {
    const Capsule &c = w.capsules[i];
    Vector3Type cp = closest_on_segment(center, detail::capsule_a(c), detail::capsule_b(c));
    float rr = radius + c.radius;
    float dx = center.x - cp.x, dy = center.y - cp.y, dz = center.z - cp.z;
    if (dx * dx + dy * dy + dz * dz <= rr * rr) out.push_back({Kind::Capsule, i, c.material});
  }
  for (int i = 0; i < (int)w.heightfields.size(); i++) {
    const Heightfield &h = w.heightfields[i];
    if (!h.sample) continue;
    // Solid below the surface: overlap iff at some (x, z) in the sphere's
    // XZ disc the sphere's underside reaches the surface. Sampled on the
    // shared heightfield grid over disc ∩ bounds, plus the disc point
    // closest to the centre, so a peak under the sphere's edge counts.
    float x0 = std::max(center.x - radius, h.min_x), x1 = std::min(center.x + radius, h.max_x);
    float z0 = std::max(center.z - radius, h.min_z), z1 = std::min(center.z + radius, h.max_z);
    if (x0 > x1 || z0 > z1) continue;
    auto reaches = [&](float x, float z) {
      float dx = center.x - x, dz = center.z - z;
      float d2 = dx * dx + dz * dz;
      if (d2 > radius * radius) return false;
      float underside = center.y - std::sqrt(radius * radius - d2);
      return underside <= h.sample(x, z);
    };
    bool hit = reaches(std::clamp(center.x, h.min_x, h.max_x), std::clamp(center.z, h.min_z, h.max_z));
    int nx = detail::hf_grid_intervals(x0, x1), nz = detail::hf_grid_intervals(z0, z1);
    for (int a = 0; a <= nx && !hit; a++) {
      float x = nx == 0 ? x0 : x0 + (x1 - x0) * (float)a / (float)nx;
      for (int b = 0; b <= nz && !hit; b++) {
        float z = nz == 0 ? z0 : z0 + (z1 - z0) * (float)b / (float)nz;
        hit = reaches(x, z);
      }
    }
    if (hit) out.push_back({Kind::Heightfield, i, h.material});
  }
  (void)q;
  return out;
}

inline Vector3Type push_out_sphere(const World &w, Vector3Type center, float radius) {
  Vector3Type best{0, 0, 0};
  float best_len = 0;
  auto consider = [&](Vector3Type push) {
    float l = push.x * push.x + push.y * push.y + push.z * push.z;
    if (l > best_len) { best_len = l; best = push; }
  };
  for (const AABB &b : w.aabbs) {
    if (detail::point_in_aabb(center, b)) {
      float dxl = center.x - b.min.x, dxr = b.max.x - center.x;
      float dyl = center.y - b.min.y, dyr = b.max.y - center.y;
      float dzl = center.z - b.min.z, dzr = b.max.z - center.z;
      float m = dxl; Vector3Type push{-(dxl + radius), 0, 0};
      if (dxr < m) { m = dxr; push = {dxr + radius, 0, 0}; }
      if (dyl < m) { m = dyl; push = {0, -(dyl + radius), 0}; }
      if (dyr < m) { m = dyr; push = {0, dyr + radius, 0}; }
      if (dzl < m) { m = dzl; push = {0, 0, -(dzl + radius)}; }
      if (dzr < m) { push = {0, 0, dzr + radius}; }
      consider(push);
    } else {
      Vector3Type cp = detail::closest_point_aabb(center, b);
      Vector3Type delta{center.x - cp.x, center.y - cp.y, center.z - cp.z};
      float dist = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
      if (dist < radius && dist > 1e-8f) consider({(delta.x * (1.f / dist)) * (radius - dist), (delta.y * (1.f / dist)) * (radius - dist), (delta.z * (1.f / dist)) * (radius - dist)});
    }
  }
  for (const Sphere &s : w.spheres) {
    Vector3Type delta{center.x - s.center.x, center.y - s.center.y, center.z - s.center.z};
    float dist = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z), rr = radius + s.radius;
    if (dist < rr) consider(dist > 1e-8f ? Vector3Type{(delta.x * (1.f / dist)) * (rr - dist), (delta.y * (1.f / dist)) * (rr - dist), (delta.z * (1.f / dist)) * (rr - dist)} : Vector3Type{0, rr, 0});
  }
  for (const Capsule &c : w.capsules) {
    Vector3Type cp = closest_on_segment(center, detail::capsule_a(c), detail::capsule_b(c));
    Vector3Type delta{center.x - cp.x, center.y - cp.y, center.z - cp.z};
    float dist = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z), rr = radius + c.radius;
    if (dist < rr) consider(dist > 1e-8f ? Vector3Type{(delta.x * (1.f / dist)) * (rr - dist), (delta.y * (1.f / dist)) * (rr - dist), (delta.z * (1.f / dist)) * (rr - dist)} : Vector3Type{0, rr, 0});
  }
  for (const Heightfield &h : w.heightfields) {
    if (!h.sample || center.x < h.min_x || center.x > h.max_x || center.z < h.min_z || center.z > h.max_z) continue;
    float ground = h.sample(center.x, center.z);
    if (center.y - radius < ground) consider({0, ground + radius - center.y, 0});
  }
  return best;
}

inline std::optional<float> ground_height(const World &w, float x, float z) {
  std::optional<float> best;
  for (const Heightfield &h : w.heightfields) {
    if (!h.sample || x < h.min_x || x > h.max_x || z < h.min_z || z > h.max_z) continue;
    float y = h.sample(x, z);
    if (!best || y > *best) best = y;
  }
  return best;
}

}
