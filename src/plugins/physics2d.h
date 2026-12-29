#pragma once

#include <algorithm>
#include <cmath>
#include <optional>

#include "../developer.h"
#include "math3d.h"

namespace afterhours::physics2d {

constexpr float MIN_RADIUS = 1e-6f;
constexpr float REL_EPS = 1e-6f;

inline float approach(float current, float target, float max_delta) {
  max_delta = std::max(0.f, max_delta);
  if (current < target) return std::min(current + max_delta, target);
  return std::max(current - max_delta, target);
}

inline Vector2Type approach_vec(Vector2Type cur, Vector2Type target,
                                float max_delta) {
  return vector2_move_towards(cur, target, std::max(0.f, max_delta));
}

struct HorizontalParams {
  float max_speed = 200.f;
  float accel = 2000.f;
  float decel = 2500.f;
  float air_accel = 1200.f;
  float air_decel = 200.f;
  float turn_boost = 1.5f;
  float stop_snap = 5.f;
};

inline float horizontal_velocity(float vx, float input, float dt,
                                 const HorizontalParams &p, bool grounded) {
  input = std::clamp(input, -1.f, 1.f);
  float desired = input * p.max_speed;
  if (input == 0.f) {
    float next = approach(vx, 0.f, (grounded ? p.decel : p.air_decel) * dt);
    return (grounded && std::fabs(next) < p.stop_snap) ? 0.f : next;
  }
  float rate = grounded ? p.accel : p.air_accel;
  if (vx != 0.f && (vx > 0.f) != (desired > 0.f)) rate *= p.turn_boost;
  return approach(vx, desired, rate * dt);
}

// Y-up. At target, skip t=0 if later crossing exists.
inline std::optional<float> time_until_height(float y, float vy, float target_y,
                                              float gravity) {
  float c = y - target_y;
  if (gravity == 0.f) {
    if (vy == 0.f) return c == 0.f ? std::optional<float>(0.f) : std::nullopt;
    float t = -c / vy;
    return t >= 0.f ? std::optional<float>(t) : std::nullopt;
  }
  float disc = vy * vy - 2.f * gravity * c;
  if (disc < 0.f) return std::nullopt;
  float sq = std::sqrt(disc);
  float r0 = (-vy - sq) / gravity, r1 = (-vy + sq) / gravity;
  if (c == 0.f) return std::max(r0, r1);
  float lo = std::min(r0, r1), hi = std::max(r0, r1);
  if (lo >= 0.f) return lo;
  return hi >= 0.f ? std::optional<float>(hi) : std::nullopt;
}

inline std::optional<float> intercept_time(Vector2Type from,
                                           Vector2Type target_pos,
                                           Vector2Type target_vel,
                                           float speed) {
  if (speed <= 0.f) return std::nullopt;
  float tv2 = vector2_length_sqr(target_vel);
  float a = tv2 - speed * speed;
  float b = 2.f * vector2_dot_product(vector2_subtract(target_pos, from),
                                      target_vel);
  float c = distance_sq(target_pos, from);
  if (c == 0.f) return 0.f;
  float a_scale = std::max(speed * speed, tv2);
  if (std::fabs(a) <= REL_EPS * a_scale) {
    float dist = std::sqrt(c);
    float vmax = std::max(speed, std::sqrt(tv2));
    if (std::fabs(b) <= REL_EPS * dist * vmax) return std::nullopt;
    float t = -c / b;
    return t >= 0.f ? std::optional<float>(t) : std::nullopt;
  }
  float disc = b * b - 4.f * a * c;
  if (disc < 0.f) return std::nullopt;
  float sq = std::sqrt(disc);
  float r0 = (-b - sq) / (2.f * a), r1 = (-b + sq) / (2.f * a);
  float lo = std::min(r0, r1), hi = std::max(r0, r1);
  if (lo >= 0.f) return lo;
  return hi >= 0.f ? std::optional<float>(hi) : std::nullopt;
}

inline std::optional<Vector2Type> intercept_point(Vector2Type from,
                                                  Vector2Type target_pos,
                                                  Vector2Type target_vel,
                                                  float speed) {
  auto t = intercept_time(from, target_pos, target_vel, speed);
  if (!t) return std::nullopt;
  return vector2_add(target_pos, vector2_scale(target_vel, *t));
}

inline Vector2Type arrive_desired_velocity(Vector2Type pos, Vector2Type target,
                                           float max_speed, float slow_radius,
                                           float stop_radius = 0.f) {
  Vector2Type delta = vector2_subtract(target, pos);
  float dist = vector2_length(delta);
  if (dist <= stop_radius || dist == 0.f) return {};
  float speed = max_speed;
  if (slow_radius > stop_radius && dist < slow_radius)
    speed = max_speed * (dist - stop_radius) / (slow_radius - stop_radius);
  return vector2_scale(delta, speed / dist);
}

inline Vector2Type arrive_velocity(Vector2Type pos, Vector2Type vel,
                                   Vector2Type target, float max_speed,
                                   float slow_radius, float max_accel, float dt,
                                   float stop_radius = 0.f) {
  Vector2Type desired =
      arrive_desired_velocity(pos, target, max_speed, slow_radius, stop_radius);
  Vector2Type next = approach_vec(vel, desired, max_accel * dt);
  if (dt > 0.f) {
    float dist = vector2_distance(pos, target);
    float sp = vector2_length(next);
    float cap = dist / dt;
    if (dist > 0.f && sp > cap) next = vector2_scale(next, cap / sp);
  }
  return next;
}

struct Ellipse {
  Vector2Type center{};
  Vector2Type radii{1.f, 1.f};
};

inline float ellipse_metric(Vector2Type delta, Vector2Type combined_radii) {
  float sx = delta.x / std::max(combined_radii.x, MIN_RADIUS);
  float sy = delta.y / std::max(combined_radii.y, MIN_RADIUS);
  return sx * sx + sy * sy;
}

// Combined radii: exact point-ellipse, approximate ellipse-ellipse.
inline bool ellipses_overlap(Ellipse a, Ellipse b) {
  Vector2Type delta = vector2_subtract(b.center, a.center);
  Vector2Type radii = vector2_add(a.radii, b.radii);
  return ellipse_metric(delta, radii) <= 1.f;
}

struct SweepHit {
  float t = 0.f;
  Vector2Type normal{};
  Vector2Type point{};
};

inline std::optional<SweepHit> swept_ellipse(Ellipse moving,
                                             Vector2Type displacement,
                                             Ellipse fixed) {
  Vector2Type radii = vector2_add(moving.radii, fixed.radii);
  Vector2Type rel = vector2_subtract(moving.center, fixed.center);
  if (radii.x <= 0.f || radii.y <= 0.f) {
    if (rel.x == 0.f && rel.y == 0.f)
      return SweepHit{0.f, {1.f, 0.f}, moving.center};
    return std::nullopt;
  }
  auto normal = [&](Vector2Type delta) {
    Vector2Type n{delta.x / (radii.x * radii.x),
                   delta.y / (radii.y * radii.y)};
    return vector2_length(n) > 0.f ? vector2_normalize(n)
                                    : Vector2Type{1.f, 0.f};
  };
  Vector2Type s0{rel.x / radii.x, rel.y / radii.y};
  Vector2Type sd{displacement.x / radii.x, displacement.y / radii.y};
  float a = vector2_length_sqr(sd);
  float c = vector2_length_sqr(s0) - 1.f;
  if (c <= 0.f) return SweepHit{0.f, normal(rel), moving.center};
  if (a == 0.f) return std::nullopt;
  float b = 2.f * vector2_dot_product(s0, sd);
  float disc = b * b - 4.f * a * c;
  if (disc < 0.f) return std::nullopt;
  float t = (-b - std::sqrt(disc)) / (2.f * a);
  if (t < 0.f || t > 1.f) return std::nullopt;
  Vector2Type centre = vector2_add(moving.center, vector2_scale(displacement, t));
  Vector2Type delta = vector2_subtract(centre, fixed.center);
  return SweepHit{t, normal(delta), centre};
}

inline Vector2Type ellipse_separation(Ellipse a, Ellipse b) {
  if (!ellipses_overlap(a, b)) return {};
  Vector2Type radii = vector2_add(a.radii, b.radii);
  Vector2Type delta = vector2_subtract(a.center, b.center);
  if (vector2_length_sqr(delta) == 0.f) return {radii.x, 0.f};
  float m = std::sqrt(ellipse_metric(delta, radii));
  return vector2_subtract(vector2_scale(delta, 1.f / m), delta);
}

}
