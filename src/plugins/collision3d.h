#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "math3d.h"

// Heightfield solid iff y <= sample(x,z) inside XZ bounds.
// Sampling can miss narrower peaks; other shapes are exact.
// Inside/on ray origin: t=0, point=origin, normal=-dir.
namespace afterhours::collision3d {

inline constexpr float HEIGHTFIELD_SAMPLE_STEP = 0.25f;
inline constexpr int HEIGHTFIELD_MAX_GRID_POINTS = 65;
inline constexpr int HEIGHTFIELD_MAX_RAY_STEPS = 8192;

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
inline Vector3Type normalize_or_zero(Vector3Type v) {
  float l = vector3_length(v);
  return l > 1e-8f ? vector3_scale(v, 1.f / l) : Vector3Type{0, 0, 0};
}
inline bool point_in_aabb(Vector3Type p, const AABB &b) {
  return p.x >= b.min.x && p.x <= b.max.x && p.y >= b.min.y && p.y <= b.max.y && p.z >= b.min.z && p.z <= b.max.z;
}
// d is unit length.
inline bool ray_aabb(Vector3Type o, Vector3Type d, const AABB &b, float &t_out, Vector3Type &n_out) {
  if (point_in_aabb(o, b)) {
    t_out = 0.f;
    n_out = vector3_negate(d);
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
  Vector3Type oc = vector3_subtract(o, c);
  float cc = vector3_length_sqr(oc) - r * r;
  if (cc <= 0.f) {
    t_out = 0.f;
    n_out = vector3_negate(d);
    return true;
  }
  float b = vector3_dot_product(oc, d), disc = b * b - cc;
  if (disc < 0) return false;
  float t = -b - std::sqrt(disc);
  if (t < 0) return false;
  t_out = t;
  n_out = normalize_or_zero(vector3_subtract(vector3_add(o, vector3_scale(d, t)), c));
  return true;
}

inline Vector3Type capsule_a(const Capsule &c) { return {c.center.x, c.center.y - c.half_height, c.center.z}; }

inline Vector3Type capsule_b(const Capsule &c) { return {c.center.x, c.center.y + c.half_height, c.center.z}; }

// Capsules are Y-only, so the shaft point is just a clamped y.
inline Vector3Type closest_on_capsule(Vector3Type p, const Capsule &c) {
  float a = capsule_a(c).y, b = capsule_b(c).y;
  return {c.center.x, std::clamp(p.y, std::min(a, b), std::max(a, b)), c.center.z};
}

inline Vector3Type closest_point_aabb(Vector3Type p, const AABB &b) {
  return {std::clamp(p.x, b.min.x, b.max.x), std::clamp(p.y, b.min.y, b.max.y), std::clamp(p.z, b.min.z, b.max.z)};
}

// Exact for a Y-capsule: independent x/z point gaps plus the y interval gap.
inline float capsule_aabb_dist_sq(const Capsule &c, Vector3Type qmin, Vector3Type qmax) {
  auto gap = [](float lo, float hi, float qlo, float qhi) {
    return std::max({qlo - hi, lo - qhi, 0.f});
  };
  float a = capsule_a(c).y, b = capsule_b(c).y;
  float dx = gap(c.center.x, c.center.x, qmin.x, qmax.x);
  float dy = gap(std::min(a, b), std::max(a, b), qmin.y, qmax.y);
  float dz = gap(c.center.z, c.center.z, qmin.z, qmax.z);
  return dx * dx + dy * dy + dz * dz;
}

// Endpoints included; cap grows spacing.
inline int hf_grid_intervals(float lo, float hi) {
  if (hi - lo < 1e-12f) return 0;
  int intervals = (int)std::ceil((hi - lo) / HEIGHTFIELD_SAMPLE_STEP);
  return std::clamp(intervals, 1, HEIGHTFIELD_MAX_GRID_POINTS - 1);
}

// Visits grid points until fn returns true.
template <typename Fn>
inline void hf_for_grid(float x0, float x1, float z0, float z1, Fn &&fn) {
  int nx = hf_grid_intervals(x0, x1), nz = hf_grid_intervals(z0, z1);
  for (int i = 0; i <= nx; i++) {
    float x = nx == 0 ? x0 : x0 + (x1 - x0) * (float)i / (float)nx;
    for (int j = 0; j <= nz; j++) {
      float z = nz == 0 ? z0 : z0 + (z1 - z0) * (float)j / (float)nz;
      if (fn(x, z)) return;
    }
  }
}

inline float hf_max_over_rect(const Heightfield &h, float x0, float x1, float z0, float z1) {
  float best = -std::numeric_limits<float>::max();
  hf_for_grid(x0, x1, z0, z1, [&](float x, float z) {
    best = std::max(best, h.sample(x, z));
    return false;
  });
  return best;
}

inline Vector3Type hf_normal(const Heightfield &h, float x, float z) {
  float e = 0.1f;
  float dx = h.sample(x + e, z) - h.sample(x - e, z);
  float dz = h.sample(x, z + e) - h.sample(x, z - e);
  return normalize_or_zero({-dx / (2 * e), 1.f, -dz / (2 * e)});
}

// Zero when separated; coincident centers push straight up.
inline Vector3Type radial_push(Vector3Type center, Vector3Type from, float rr) {
  Vector3Type delta = vector3_subtract(center, from);
  float dist = vector3_length(delta);
  if (dist >= rr) return {0, 0, 0};
  return dist > 1e-8f ? vector3_scale(delta, (rr - dist) / dist) : Vector3Type{0, rr, 0};
}
}

inline std::optional<Hit> raycast(const World &w, Vector3Type origin, Vector3Type dir, float max_dist = 1e4f) {
  float dl = vector3_length(dir);
  if (dl < 1e-8f || max_dist < 0) return std::nullopt;
  Vector3Type d = vector3_scale(dir, 1.f / dl);
  std::optional<Hit> best;
  auto consider = [&](float t, Vector3Type n, MaterialId m, Kind k, int idx) {
    if (t < 0 || t > max_dist) return;
    if (!best || t < best->t) {
      best = Hit{t, vector3_add(origin, vector3_scale(d, t)), detail::normalize_or_zero(n), m, k, idx};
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
    if (vector3_distance_sqr(origin, detail::closest_on_capsule(origin, c)) <= c.radius * c.radius) {
      consider(0.f, vector3_negate(d), c.material, Kind::Capsule, i);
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
    auto at = [&](float t) { return vector3_add(origin, vector3_scale(d, t)); };
    auto f_at = [&](float t) { Vector3Type p = at(t); return p.y - h.sample(p.x, p.z); };
    // Clip XZ so march scales with terrain, not max_dist.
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
      consider(0.f, vector3_negate(d), h.material, Kind::Heightfield, i);
      continue;
    }
    if (f_at(t0) <= 0.f) {
      // Entered the bounds already below the surface: the solid's side face.
      consider(t0, entry_normal, h.material, Kind::Heightfield, i);
      continue;
    }
    float xz_len = std::sqrt(d.x * d.x + d.z * d.z) * (t1 - t0);
    int steps = std::clamp((int)std::ceil(xz_len / HEIGHTFIELD_SAMPLE_STEP), 1, HEIGHTFIELD_MAX_RAY_STEPS);
    float prev_t = t0;
    for (int s = 1; s <= steps; s++) {
      float t = t0 + (t1 - t0) * (float)s / (float)steps;
      if (f_at(t) <= 0.f) {
        float lo = prev_t, hi = t;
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
    if (vector3_distance_sqr(s.center, detail::closest_point_aabb(s.center, {qmin, qmax, 0})) <= s.radius * s.radius)
      out.push_back({Kind::Sphere, i, s.material});
  }
  for (int i = 0; i < (int)w.capsules.size(); i++) {
    const Capsule &c = w.capsules[i];
    float dist_sq = detail::capsule_aabb_dist_sq(c, qmin, qmax);
    if (dist_sq <= c.radius * c.radius) out.push_back({Kind::Capsule, i, c.material});
  }
  for (int i = 0; i < (int)w.heightfields.size(); i++) {
    const Heightfield &h = w.heightfields[i];
    if (!h.sample || qmax.x < h.min_x || qmin.x > h.max_x || qmax.z < h.min_z || qmin.z > h.max_z) continue;
    float x0 = std::max(qmin.x, h.min_x), x1 = std::min(qmax.x, h.max_x);
    float z0 = std::max(qmin.z, h.min_z), z1 = std::min(qmax.z, h.max_z);
    if (detail::hf_max_over_rect(h, x0, x1, z0, z1) >= qmin.y) out.push_back({Kind::Heightfield, i, h.material});
  }
  return out;
}

inline std::vector<Overlap> overlap_sphere(const World &w, Vector3Type center, float radius) {
  std::vector<Overlap> out;
  for (int i = 0; i < (int)w.aabbs.size(); i++) {
    if (vector3_distance_sqr(center, detail::closest_point_aabb(center, w.aabbs[i])) <= radius * radius)
      out.push_back({Kind::AABB, i, w.aabbs[i].material});
  }
  for (int i = 0; i < (int)w.spheres.size(); i++) {
    float rr = radius + w.spheres[i].radius;
    if (vector3_distance_sqr(center, w.spheres[i].center) <= rr * rr) out.push_back({Kind::Sphere, i, w.spheres[i].material});
  }
  for (int i = 0; i < (int)w.capsules.size(); i++) {
    const Capsule &c = w.capsules[i];
    float rr = radius + c.radius;
    if (vector3_distance_sqr(center, detail::closest_on_capsule(center, c)) <= rr * rr) out.push_back({Kind::Capsule, i, c.material});
  }
  for (int i = 0; i < (int)w.heightfields.size(); i++) {
    const Heightfield &h = w.heightfields[i];
    if (!h.sample) continue;
    // Grid plus closest disc point, so edge peaks count.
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
    if (!hit) detail::hf_for_grid(x0, x1, z0, z1, [&](float x, float z) { return hit = reaches(x, z); });
    if (hit) out.push_back({Kind::Heightfield, i, h.material});
  }
  return out;
}

inline Vector3Type push_out_sphere(const World &w, Vector3Type center, float radius) {
  Vector3Type best{0, 0, 0};
  float best_len = 0;
  auto consider = [&](Vector3Type push) {
    float l = vector3_length_sqr(push);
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
      consider(detail::radial_push(center, detail::closest_point_aabb(center, b), radius));
    }
  }
  for (const Sphere &s : w.spheres) consider(detail::radial_push(center, s.center, radius + s.radius));
  for (const Capsule &c : w.capsules)
    consider(detail::radial_push(center, detail::closest_on_capsule(center, c), radius + c.radius));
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
