#pragma once

// Backend-agnostic math with raymath semantics and names: vector2_*,
// vector3_*, vector4_*, matrix_*, quaternion_* mirror raymath's
// Vector2*/Vector3*/Vector4*/Matrix*/Quaternion* functions one-to-one
// (pinned against raymath by math3d_test). Matrices are column-major
// (m0..m3 first column), matching raylib::Matrix layout, so MatrixType
// values interop with raylib calls unchanged. The legacy short names
// (Vec3/Quat/Mat4, quat_identity, multiply, TRS/to_mat4) keep their
// existing behaviour for current consumers.

#include <array>
#include <cmath>

#include "../config.h"
#include "../developer.h"

namespace afterhours {

using Vec2 = Vector2Type;
using Vec3 = Vector3Type;
using Vec4 = Vector4Type;
using Mat4 = MatrixType;

#ifdef AFTER_HOURS_USE_RAYLIB
using Quat = raylib::Quaternion;
#else
struct Quat {
  float x = 0.f, y = 0.f, z = 0.f, w = 1.f;
};
#endif

// --- scalar helpers (raymath Clamp/Lerp/Normalize/Remap/Wrap/FloatEquals) ---

inline float clamp(float value, float min_v, float max_v) {
  return value < min_v ? min_v : (value > max_v ? max_v : value);
}
inline float lerp(float start, float end, float amount) {
  return start + (end - start) * amount;
}
inline float normalize(float value, float start, float end) {
  return (value - start) / (end - start);
}
inline float remap(float value, float in_start, float in_end, float out_start,
                   float out_end) {
  return out_start +
         (out_end - out_start) * ((value - in_start) / (in_end - in_start));
}
inline float wrap(float value, float min_v, float max_v) {
  const float range = max_v - min_v;
  return range == 0.f ? min_v
                      : value - range * std::floor((value - min_v) / range);
}
inline bool float_equals(float x, float y) {
  return std::abs(x - y) <= 1e-6f * std::max(1.f, std::max(std::abs(x), std::abs(y)));
}

// --- Vector2 ---

inline Vec2 vector2_zero() { return {0, 0}; }
inline Vec2 vector2_one() { return {1, 1}; }
inline Vec2 vector2_add(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 vector2_add_value(Vec2 a, float v) { return {a.x + v, a.y + v}; }
inline Vec2 vector2_subtract(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 vector2_subtract_value(Vec2 a, float v) {
  return {a.x - v, a.y - v};
}
inline float vector2_length_sqr(Vec2 v) { return v.x * v.x + v.y * v.y; }
inline float vector2_length(Vec2 v) { return std::sqrt(vector2_length_sqr(v)); }
inline float vector2_dot_product(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
inline float vector2_distance_sqr(Vec2 a, Vec2 b) {
  return vector2_length_sqr(vector2_subtract(a, b));
}
inline float vector2_distance(Vec2 a, Vec2 b) {
  return std::sqrt(vector2_distance_sqr(a, b));
}
inline float vector2_angle(Vec2 a, Vec2 b) {
  const float dot = vector2_dot_product(a, b);
  const float det = a.x * b.y - a.y * b.x;
  return std::atan2(det, dot);
}
inline float vector2_line_angle(Vec2 start, Vec2 end) {
  return std::atan2(end.y - start.y, end.x - start.x);
}
inline Vec2 vector2_scale(Vec2 v, float s) { return {v.x * s, v.y * s}; }
inline Vec2 vector2_multiply(Vec2 a, Vec2 b) { return {a.x * b.x, a.y * b.y}; }
inline Vec2 vector2_negate(Vec2 v) { return {-v.x, -v.y}; }
inline Vec2 vector2_divide(Vec2 a, Vec2 b) { return {a.x / b.x, a.y / b.y}; }
inline Vec2 vector2_normalize(Vec2 v) {
  const float l = vector2_length(v);
  return l > 0.f ? vector2_scale(v, 1.f / l) : Vec2{0, 0};
}
inline Vec2 vector2_transform(Vec2 v, MatrixType m) {
  return {m.m0 * v.x + m.m4 * v.y + m.m12, m.m1 * v.x + m.m5 * v.y + m.m13};
}
inline Vec2 vector2_lerp(Vec2 a, Vec2 b, float t) {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}
inline Vec2 vector2_reflect(Vec2 v, Vec2 normal) {
  const float d = vector2_dot_product(v, normal);
  return {v.x - 2 * d * normal.x, v.y - 2 * d * normal.y};
}
inline Vec2 vector2_rotate(Vec2 v, float angle) {
  const float c = std::cos(angle), s = std::sin(angle);
  return {v.x * c - v.y * s, v.x * s + v.y * c};
}
inline Vec2 vector2_move_towards(Vec2 v, Vec2 target, float max_dist) {
  const Vec2 d = vector2_subtract(target, v);
  const float l = vector2_length(d);
  if (l <= max_dist || l == 0.f)
    return target;
  return vector2_add(v, vector2_scale(d, max_dist / l));
}
inline Vec2 vector2_invert(Vec2 v) { return {1.f / v.x, 1.f / v.y}; }
inline Vec2 vector2_clamp(Vec2 v, Vec2 min_v, Vec2 max_v) {
  return {clamp(v.x, min_v.x, max_v.x), clamp(v.y, min_v.y, max_v.y)};
}
inline Vec2 vector2_clamp_value(Vec2 v, float min_v, float max_v) {
  const float l = vector2_length(v);
  if (l == 0.f)
    return v;
  return vector2_scale(v, clamp(l, min_v, max_v) / l);
}
inline bool vector2_equals(Vec2 a, Vec2 b) {
  return float_equals(a.x, b.x) && float_equals(a.y, b.y);
}
inline Vec2 vector2_refract(Vec2 v, Vec2 normal, float ratio) {
  const float cosi = -vector2_dot_product(normal, v);
  const float k = 1.f - ratio * ratio * (1.f - cosi * cosi);
  if (k < 0.f)
    return {0, 0};
  return vector2_add(vector2_scale(v, ratio),
                     vector2_scale(normal, ratio * cosi - std::sqrt(k)));
}

// --- Vector3 ---

inline Vec3 vector3_zero() { return {0, 0, 0}; }
inline Vec3 vector3_one() { return {1, 1, 1}; }
inline Vec3 vector3_add(Vec3 a, Vec3 b) {
  return {a.x + b.x, a.y + b.y, a.z + b.z};
}
inline Vec3 vector3_add_value(Vec3 a, float v) {
  return {a.x + v, a.y + v, a.z + v};
}
inline Vec3 vector3_subtract(Vec3 a, Vec3 b) {
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}
inline Vec3 vector3_subtract_value(Vec3 a, float v) {
  return {a.x - v, a.y - v, a.z - v};
}
inline Vec3 vector3_scale(Vec3 v, float s) { return {v.x * s, v.y * s, v.z * s}; }
inline Vec3 vector3_multiply(Vec3 a, Vec3 b) {
  return {a.x * b.x, a.y * b.y, a.z * b.z};
}
inline Vec3 vector3_cross_product(Vec3 a, Vec3 b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
          a.x * b.y - a.y * b.x};
}
inline Vec3 vector3_perpendicular(Vec3 v) {
  const Vec3 abs_v{std::abs(v.x), std::abs(v.y), std::abs(v.z)};
  const Vec3 other = (abs_v.x <= abs_v.y && abs_v.x <= abs_v.z)
                         ? Vec3{1, 0, 0}
                         : (abs_v.y <= abs_v.z ? Vec3{0, 1, 0} : Vec3{0, 0, 1});
  return vector3_cross_product(v, other);
}
inline float vector3_length_sqr(Vec3 v) {
  return v.x * v.x + v.y * v.y + v.z * v.z;
}
inline float vector3_length(Vec3 v) { return std::sqrt(vector3_length_sqr(v)); }
inline float vector3_dot_product(Vec3 a, Vec3 b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline float vector3_distance_sqr(Vec3 a, Vec3 b) {
  return vector3_length_sqr(vector3_subtract(a, b));
}
inline float vector3_distance(Vec3 a, Vec3 b) {
  return std::sqrt(vector3_distance_sqr(a, b));
}
inline float vector3_angle(Vec3 a, Vec3 b) {
  const float denom = vector3_length(a) * vector3_length(b);
  return denom == 0.f
             ? 0.f
             : std::acos(clamp(vector3_dot_product(a, b) / denom, -1.f, 1.f));
}
inline Vec3 vector3_negate(Vec3 v) { return {-v.x, -v.y, -v.z}; }
inline Vec3 vector3_divide(Vec3 a, Vec3 b) {
  return {a.x / b.x, a.y / b.y, a.z / b.z};
}
inline Vec3 vector3_normalize(Vec3 v) {
  const float l = vector3_length(v);
  return l > 0.f ? vector3_scale(v, 1.f / l) : Vec3{0, 0, 0};
}
inline void vector3_ortho_normalize(Vec3 *v1, Vec3 *v2) {
  Vec3 n1 = vector3_normalize(*v1);
  Vec3 n2 = vector3_normalize(vector3_subtract(
      *v2, vector3_scale(n1, vector3_dot_product(*v2, n1))));
  Vec3 n3 = vector3_cross_product(n1, n2);
  *v1 = n1;
  *v2 = vector3_cross_product(n3, n1);
}
inline Vec3 vector3_transform(Vec3 v, MatrixType m) {
  return {m.m0 * v.x + m.m4 * v.y + m.m8 * v.z + m.m12,
          m.m1 * v.x + m.m5 * v.y + m.m9 * v.z + m.m13,
          m.m2 * v.x + m.m6 * v.y + m.m10 * v.z + m.m14};
}
inline Vec3 vector3_rotate_by_quaternion(Vec3 v, Quat q);
inline Vec3 vector3_rotate_by_axis_angle(Vec3 v, Vec3 axis, float angle) {
  const Vec3 a = vector3_normalize(axis);
  const float c = std::cos(angle), s = std::sin(angle);
  return vector3_add(
      vector3_add(vector3_scale(v, c),
                  vector3_scale(vector3_cross_product(a, v), s)),
      vector3_scale(a, vector3_dot_product(a, v) * (1 - c)));
}
inline Vec3 vector3_lerp(Vec3 a, Vec3 b, float t) {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
          a.z + (b.z - a.z) * t};
}
inline Vec3 vector3_reflect(Vec3 v, Vec3 normal) {
  return vector3_subtract(
      v, vector3_scale(normal, 2 * vector3_dot_product(v, normal)));
}
inline Vec3 vector3_min(Vec3 a, Vec3 b) {
  return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
}
inline Vec3 vector3_max(Vec3 a, Vec3 b) {
  return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
}
inline Vec3 vector3_barycenter(Vec3 p, Vec3 a, Vec3 b, Vec3 c) {
  const Vec3 v0 = vector3_subtract(b, a), v1 = vector3_subtract(c, a),
             v2 = vector3_subtract(p, a);
  const float d00 = vector3_dot_product(v0, v0);
  const float d01 = vector3_dot_product(v0, v1);
  const float d11 = vector3_dot_product(v1, v1);
  const float d20 = vector3_dot_product(v2, v0);
  const float d21 = vector3_dot_product(v2, v1);
  const float denom = d00 * d11 - d01 * d01;
  const float v = denom == 0.f ? 0.f : (d11 * d20 - d01 * d21) / denom;
  const float w = denom == 0.f ? 0.f : (d00 * d21 - d01 * d20) / denom;
  return {1 - v - w, v, w};
}
inline Vec3 vector3_move_towards(Vec3 v, Vec3 target, float max_dist) {
  const Vec3 d = vector3_subtract(target, v);
  const float l = vector3_length(d);
  if (l <= max_dist || l == 0.f)
    return target;
  return vector3_add(v, vector3_scale(d, max_dist / l));
}
inline Vec3 vector3_invert(Vec3 v) { return {1.f / v.x, 1.f / v.y, 1.f / v.z}; }
inline Vec3 vector3_clamp(Vec3 v, Vec3 min_v, Vec3 max_v) {
  return {clamp(v.x, min_v.x, max_v.x), clamp(v.y, min_v.y, max_v.y),
          clamp(v.z, min_v.z, max_v.z)};
}
inline Vec3 vector3_clamp_value(Vec3 v, float min_v, float max_v) {
  const float l = vector3_length(v);
  if (l == 0.f)
    return v;
  return vector3_scale(v, clamp(l, min_v, max_v) / l);
}
inline bool vector3_equals(Vec3 a, Vec3 b) {
  return float_equals(a.x, b.x) && float_equals(a.y, b.y) &&
         float_equals(a.z, b.z);
}
inline Vec3 vector3_refract(Vec3 v, Vec3 normal, float ratio) {
  const float cosi = -vector3_dot_product(normal, v);
  const float k = 1.f - ratio * ratio * (1.f - cosi * cosi);
  if (k < 0.f)
    return {0, 0, 0};
  return vector3_add(vector3_scale(v, ratio),
                     vector3_scale(normal, ratio * cosi - std::sqrt(k)));
}

// --- Vector4 ---

inline Vec4 vector4_zero() { return {0, 0, 0, 0}; }
inline Vec4 vector4_one() { return {1, 1, 1, 1}; }
inline Vec4 vector4_add(Vec4 a, Vec4 b) {
  return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}
inline Vec4 vector4_add_value(Vec4 a, float v) {
  return {a.x + v, a.y + v, a.z + v, a.w + v};
}
inline Vec4 vector4_subtract(Vec4 a, Vec4 b) {
  return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}
inline Vec4 vector4_subtract_value(Vec4 a, float v) {
  return {a.x - v, a.y - v, a.z - v, a.w - v};
}
inline float vector4_length_sqr(Vec4 v) {
  return v.x * v.x + v.y * v.y + v.z * v.z + v.w * v.w;
}
inline float vector4_length(Vec4 v) { return std::sqrt(vector4_length_sqr(v)); }
inline float vector4_dot_product(Vec4 a, Vec4 b) {
  return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}
inline float vector4_distance_sqr(Vec4 a, Vec4 b) {
  return vector4_length_sqr(vector4_subtract(a, b));
}
inline float vector4_distance(Vec4 a, Vec4 b) {
  return std::sqrt(vector4_distance_sqr(a, b));
}
inline Vec4 vector4_scale(Vec4 v, float s) {
  return {v.x * s, v.y * s, v.z * s, v.w * s};
}
inline Vec4 vector4_multiply(Vec4 a, Vec4 b) {
  return {a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w};
}
inline Vec4 vector4_negate(Vec4 v) { return {-v.x, -v.y, -v.z, -v.w}; }
inline Vec4 vector4_divide(Vec4 a, Vec4 b) {
  return {a.x / b.x, a.y / b.y, a.z / b.z, a.w / b.w};
}
inline Vec4 vector4_normalize(Vec4 v) {
  const float l = vector4_length(v);
  return l > 0.f ? vector4_scale(v, 1.f / l) : Vec4{0, 0, 0, 0};
}
inline Vec4 vector4_lerp(Vec4 a, Vec4 b, float t) {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
          a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t};
}
inline Vec4 vector4_move_towards(Vec4 v, Vec4 target, float max_dist) {
  const Vec4 d = vector4_subtract(target, v);
  const float l = vector4_length(d);
  if (l <= max_dist || l == 0.f)
    return target;
  return vector4_add(v, vector4_scale(d, max_dist / l));
}
inline Vec4 vector4_invert(Vec4 v) {
  return {1.f / v.x, 1.f / v.y, 1.f / v.z, 1.f / v.w};
}
inline Vec4 vector4_clamp(Vec4 v, Vec4 min_v, Vec4 max_v) {
  return {clamp(v.x, min_v.x, max_v.x), clamp(v.y, min_v.y, max_v.y),
          clamp(v.z, min_v.z, max_v.z), clamp(v.w, min_v.w, max_v.w)};
}
inline Vec4 vector4_clamp_value(Vec4 v, float min_v, float max_v) {
  const float l = vector4_length(v);
  if (l == 0.f)
    return v;
  return vector4_scale(v, clamp(l, min_v, max_v) / l);
}
inline bool vector4_equals(Vec4 a, Vec4 b) {
  return float_equals(a.x, b.x) && float_equals(a.y, b.y) &&
         float_equals(a.z, b.z) && float_equals(a.w, b.w);
}

// --- Matrix (column-major, raylib layout: m0..m3 = first column) ---

inline float matrix_determinant(MatrixType m) {
  const float a00 = m.m0, a01 = m.m1, a02 = m.m2, a03 = m.m3;
  const float a10 = m.m4, a11 = m.m5, a12 = m.m6, a13 = m.m7;
  const float a20 = m.m8, a21 = m.m9, a22 = m.m10, a23 = m.m11;
  const float a30 = m.m12, a31 = m.m13, a32 = m.m14, a33 = m.m15;
  const float b00 = a00 * a11 - a01 * a10;
  const float b01 = a00 * a12 - a02 * a10;
  const float b02 = a00 * a13 - a03 * a10;
  const float b03 = a01 * a12 - a02 * a11;
  const float b04 = a01 * a13 - a03 * a11;
  const float b05 = a02 * a13 - a03 * a12;
  const float b06 = a20 * a31 - a21 * a30;
  const float b07 = a20 * a32 - a22 * a30;
  const float b08 = a20 * a33 - a23 * a30;
  const float b09 = a21 * a32 - a22 * a31;
  const float b10 = a21 * a33 - a23 * a31;
  const float b11 = a22 * a33 - a23 * a32;
  return b00 * b11 - b01 * b10 + b02 * b09 + b03 * b08 - b04 * b07 +
         b05 * b06;
}

inline MatrixType matrix_transpose(MatrixType m) {
  MatrixType r;
  r.m0 = m.m0; r.m1 = m.m4; r.m2 = m.m8;  r.m3 = m.m12;
  r.m4 = m.m1; r.m5 = m.m5; r.m6 = m.m9;  r.m7 = m.m13;
  r.m8 = m.m2; r.m9 = m.m6; r.m10 = m.m10; r.m11 = m.m14;
  r.m12 = m.m3; r.m13 = m.m7; r.m14 = m.m11; r.m15 = m.m15;
  return r;
}

inline MatrixType matrix_identity() {
  MatrixType r{};
  r.m0 = r.m5 = r.m10 = r.m15 = 1.f;
  return r;
}

// Raymath MatrixMultiply(left, right) verbatim: raymath's storage
// convention makes this the transpose of the textbook column-major
// product, which is exactly what raylib consumers observe.
inline MatrixType matrix_multiply(MatrixType left, MatrixType right) {
  MatrixType r;
  r.m0 = left.m0 * right.m0 + left.m1 * right.m4 + left.m2 * right.m8 + left.m3 * right.m12;
  r.m1 = left.m0 * right.m1 + left.m1 * right.m5 + left.m2 * right.m9 + left.m3 * right.m13;
  r.m2 = left.m0 * right.m2 + left.m1 * right.m6 + left.m2 * right.m10 + left.m3 * right.m14;
  r.m3 = left.m0 * right.m3 + left.m1 * right.m7 + left.m2 * right.m11 + left.m3 * right.m15;
  r.m4 = left.m4 * right.m0 + left.m5 * right.m4 + left.m6 * right.m8 + left.m7 * right.m12;
  r.m5 = left.m4 * right.m1 + left.m5 * right.m5 + left.m6 * right.m9 + left.m7 * right.m13;
  r.m6 = left.m4 * right.m2 + left.m5 * right.m6 + left.m6 * right.m10 + left.m7 * right.m14;
  r.m7 = left.m4 * right.m3 + left.m5 * right.m7 + left.m6 * right.m11 + left.m7 * right.m15;
  r.m8 = left.m8 * right.m0 + left.m9 * right.m4 + left.m10 * right.m8 + left.m11 * right.m12;
  r.m9 = left.m8 * right.m1 + left.m9 * right.m5 + left.m10 * right.m9 + left.m11 * right.m13;
  r.m10 = left.m8 * right.m2 + left.m9 * right.m6 + left.m10 * right.m10 + left.m11 * right.m14;
  r.m11 = left.m8 * right.m3 + left.m9 * right.m7 + left.m10 * right.m11 + left.m11 * right.m15;
  r.m12 = left.m12 * right.m0 + left.m13 * right.m4 + left.m14 * right.m8 + left.m15 * right.m12;
  r.m13 = left.m12 * right.m1 + left.m13 * right.m5 + left.m14 * right.m9 + left.m15 * right.m13;
  r.m14 = left.m12 * right.m2 + left.m13 * right.m6 + left.m14 * right.m10 + left.m15 * right.m14;
  r.m15 = left.m12 * right.m3 + left.m13 * right.m7 + left.m14 * right.m11 + left.m15 * right.m15;
  return r;
}

inline MatrixType matrix_translate(float x, float y, float z) {
  MatrixType r = matrix_identity();
  r.m12 = x;
  r.m13 = y;
  r.m14 = z;
  return r;
}

inline MatrixType matrix_scale(float x, float y, float z) {
  MatrixType r{};
  r.m0 = x;
  r.m5 = y;
  r.m10 = z;
  r.m15 = 1.f;
  return r;
}

inline MatrixType matrix_rotate(Vec3 axis, float angle) {
  const Vec3 a = vector3_normalize(axis);
  const float c = std::cos(angle), s = std::sin(angle), t = 1 - c;
  MatrixType r;
  r.m0 = t * a.x * a.x + c;
  r.m1 = t * a.x * a.y + s * a.z;
  r.m2 = t * a.x * a.z - s * a.y;
  r.m3 = 0;
  r.m4 = t * a.x * a.y - s * a.z;
  r.m5 = t * a.y * a.y + c;
  r.m6 = t * a.y * a.z + s * a.x;
  r.m7 = 0;
  r.m8 = t * a.x * a.z + s * a.y;
  r.m9 = t * a.y * a.z - s * a.x;
  r.m10 = t * a.z * a.z + c;
  r.m11 = 0;
  r.m12 = 0;
  r.m13 = 0;
  r.m14 = 0;
  r.m15 = 1;
  return r;
}

inline MatrixType matrix_rotate_x(float angle) {
  return matrix_rotate({1, 0, 0}, angle);
}
inline MatrixType matrix_rotate_y(float angle) {
  return matrix_rotate({0, 1, 0}, angle);
}
inline MatrixType matrix_rotate_z(float angle) {
  return matrix_rotate({0, 0, 1}, angle);
}
// Raymath MatrixRotateXYZ verbatim (negated angles).
inline MatrixType matrix_rotate_xyz(Vec3 angles) {
  MatrixType r{};
  const float cosz = std::cos(-angles.z), sinz = std::sin(-angles.z);
  const float cosy = std::cos(-angles.y), siny = std::sin(-angles.y);
  const float cosx = std::cos(-angles.x), sinx = std::sin(-angles.x);
  r.m0 = cosz * cosy;
  r.m1 = (cosz * siny * sinx) - (sinz * cosx);
  r.m2 = (cosz * siny * cosx) + (sinz * sinx);
  r.m4 = sinz * cosy;
  r.m5 = (sinz * siny * sinx) + (cosz * cosx);
  r.m6 = (sinz * siny * cosx) - (cosz * sinx);
  r.m8 = -siny;
  r.m9 = cosy * sinx;
  r.m10 = cosy * cosx;
  r.m15 = 1;
  return r;
}
inline MatrixType matrix_rotate_zyx(Vec3 angles) {
  MatrixType r{};
  const float cz = std::cos(angles.z), sz = std::sin(angles.z);
  const float cy = std::cos(angles.y), sy = std::sin(angles.y);
  const float cx = std::cos(angles.x), sx = std::sin(angles.x);
  r.m0 = cz * cy;
  r.m4 = cz * sy * sx - cx * sz;
  r.m8 = sz * sx + cz * cx * sy;
  r.m1 = cy * sz;
  r.m5 = cz * cx + sz * sy * sx;
  r.m9 = cx * sz * sy - cz * sx;
  r.m2 = -sy;
  r.m6 = cy * sx;
  r.m10 = cy * cx;
  r.m15 = 1;
  return r;
}

inline MatrixType matrix_frustum(float left, float right, float bottom,
                                 float top, float near_plane, float far_plane) {
  MatrixType r{};
  const float rl = right - left, tb = top - bottom, fn = far_plane - near_plane;
  r.m0 = 2 * near_plane / rl;
  r.m5 = 2 * near_plane / tb;
  r.m8 = (right + left) / rl;
  r.m9 = (top + bottom) / tb;
  r.m10 = -(far_plane + near_plane) / fn;
  r.m11 = -1;
  r.m14 = -2 * far_plane * near_plane / fn;
  return r;
}

inline MatrixType matrix_perspective(float fov_y, float aspect,
                                     float near_plane, float far_plane) {
  const float top = near_plane * std::tan(fov_y * 0.5f);
  const float right = top * aspect;
  return matrix_frustum(-right, right, -top, top, near_plane, far_plane);
}

inline MatrixType matrix_ortho(float left, float right, float bottom,
                               float top, float near_plane, float far_plane) {
  MatrixType r{};
  const float rl = right - left, tb = top - bottom, fn = far_plane - near_plane;
  r.m0 = 2 / rl;
  r.m5 = 2 / tb;
  r.m10 = -2 / fn;
  r.m12 = -(right + left) / rl;
  r.m13 = -(top + bottom) / tb;
  r.m14 = -(far_plane + near_plane) / fn;
  r.m15 = 1;
  return r;
}

inline MatrixType matrix_look_at(Vec3 eye, Vec3 target, Vec3 up) {
  const Vec3 f = vector3_normalize(vector3_subtract(target, eye));
  const Vec3 s = vector3_normalize(vector3_cross_product(f, up));
  const Vec3 u = vector3_cross_product(s, f);
  MatrixType r = matrix_identity();
  r.m0 = s.x;
  r.m4 = s.y;
  r.m8 = s.z;
  r.m1 = u.x;
  r.m5 = u.y;
  r.m9 = u.z;
  r.m2 = -f.x;
  r.m6 = -f.y;
  r.m10 = -f.z;
  r.m12 = -vector3_dot_product(s, eye);
  r.m13 = -vector3_dot_product(u, eye);
  r.m14 = vector3_dot_product(f, eye);
  return r;
}

inline std::array<float, 16> matrix_to_float_v(MatrixType m) {
  return {m.m0, m.m1, m.m2, m.m3, m.m4, m.m5, m.m6, m.m7,
          m.m8, m.m9, m.m10, m.m11, m.m12, m.m13, m.m14, m.m15};
}

inline MatrixType matrix_invert(MatrixType m) {
  const float a00 = m.m0, a01 = m.m1, a02 = m.m2, a03 = m.m3;
  const float a10 = m.m4, a11 = m.m5, a12 = m.m6, a13 = m.m7;
  const float a20 = m.m8, a21 = m.m9, a22 = m.m10, a23 = m.m11;
  const float a30 = m.m12, a31 = m.m13, a32 = m.m14, a33 = m.m15;
  const float b00 = a00 * a11 - a01 * a10;
  const float b01 = a00 * a12 - a02 * a10;
  const float b02 = a00 * a13 - a03 * a10;
  const float b03 = a01 * a12 - a02 * a11;
  const float b04 = a01 * a13 - a03 * a11;
  const float b05 = a02 * a13 - a03 * a12;
  const float b06 = a20 * a31 - a21 * a30;
  const float b07 = a20 * a32 - a22 * a30;
  const float b08 = a20 * a33 - a23 * a30;
  const float b09 = a21 * a32 - a22 * a31;
  const float b10 = a21 * a33 - a23 * a31;
  const float b11 = a22 * a33 - a23 * a32;
  const float det =
      b00 * b11 - b01 * b10 + b02 * b09 + b03 * b08 - b04 * b07 + b05 * b06;
  MatrixType r{};
  if (det == 0.f)
    return r;
  const float inv = 1.f / det;
  r.m0 = (a11 * b11 - a12 * b10 + a13 * b09) * inv;
  r.m1 = (a02 * b10 - a01 * b11 - a03 * b09) * inv;
  r.m2 = (a31 * b05 - a32 * b04 + a33 * b03) * inv;
  r.m3 = (a22 * b04 - a21 * b05 - a23 * b03) * inv;
  r.m4 = (a12 * b08 - a10 * b11 - a13 * b07) * inv;
  r.m5 = (a00 * b11 - a02 * b08 + a03 * b07) * inv;
  r.m6 = (a32 * b02 - a30 * b05 - a33 * b01) * inv;
  r.m7 = (a20 * b05 - a22 * b02 + a23 * b01) * inv;
  r.m8 = (a10 * b10 - a11 * b08 + a13 * b06) * inv;
  r.m9 = (a01 * b08 - a00 * b10 - a03 * b06) * inv;
  r.m10 = (a30 * b04 - a31 * b02 + a33 * b00) * inv;
  r.m11 = (a21 * b02 - a20 * b04 - a23 * b00) * inv;
  r.m12 = (a11 * b07 - a10 * b09 - a12 * b06) * inv;
  r.m13 = (a00 * b09 - a01 * b07 + a02 * b06) * inv;
  r.m14 = (a31 * b01 - a30 * b03 - a32 * b00) * inv;
  r.m15 = (a20 * b03 - a21 * b01 + a22 * b00) * inv;
  return r;
}

// --- Quaternion ---

inline float quaternion_length(Quat q) {
  return std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
}
inline Quat quaternion_normalize(Quat q) {
  const float l = quaternion_length(q);
  return l > 0.f ? Quat{q.x / l, q.y / l, q.z / l, q.w / l} : Quat{0, 0, 0, 1};
}
inline Quat quaternion_invert(Quat q) {
  const float l2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
  return l2 > 0.f ? Quat{-q.x / l2, -q.y / l2, -q.z / l2, q.w / l2}
                  : Quat{0, 0, 0, 1};
}
inline Quat quaternion_identity() { return {0, 0, 0, 1}; }
inline Quat quaternion_add(Quat a, Quat b) {
  return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}
inline Quat quaternion_subtract(Quat a, Quat b) {
  return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}
inline Quat quaternion_scale(Quat q, float s) {
  return {q.x * s, q.y * s, q.z * s, q.w * s};
}
inline Quat quaternion_multiply(Quat a, Quat b) {
  return {a.x * b.w + a.w * b.x + a.y * b.z - a.z * b.y,
          a.y * b.w + a.w * b.y + a.z * b.x - a.x * b.z,
          a.z * b.w + a.w * b.z + a.x * b.y - a.y * b.x,
          a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Quat quaternion_divide(Quat a, Quat b) {
  return quaternion_multiply(a, quaternion_invert(b));
}
inline bool quaternion_equals(Quat a, Quat b) {
  return float_equals(a.x, b.x) && float_equals(a.y, b.y) &&
         float_equals(a.z, b.z) && float_equals(a.w, b.w);
}
inline Quat quaternion_lerp(Quat a, Quat b, float t) {
  return quaternion_normalize(
      {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
       a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t});
}
inline Quat quaternion_nlerp(Quat a, Quat b, float t) {
  const float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
  const float s = dot < 0.f ? -1.f : 1.f;
  return quaternion_normalize(
      {a.x + (s * b.x - a.x) * t, a.y + (s * b.y - a.y) * t,
       a.z + (s * b.z - a.z) * t, a.w + (s * b.w - a.w) * t});
}
inline Quat quaternion_slerp(Quat a, Quat b, float t) {
  float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
  if (dot < 0.f) {
    b = quaternion_scale(b, -1.f);
    dot = -dot;
  }
  if (dot > 0.9995f)
    return quaternion_nlerp(a, b, t);
  const float theta = std::acos(clamp(dot, -1.f, 1.f));
  const float sin_theta = std::sin(theta);
  const float wa = std::sin((1 - t) * theta) / sin_theta;
  const float wb = std::sin(t * theta) / sin_theta;
  return {a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb,
          a.w * wa + b.w * wb};
}
inline Quat quaternion_from_axis_angle(Vec3 axis, float angle) {
  const Vec3 a = vector3_normalize(axis);
  const float s = std::sin(angle * 0.5f);
  return {a.x * s, a.y * s, a.z * s, std::cos(angle * 0.5f)};
}
inline void quaternion_to_axis_angle(Quat q, Vec3 *axis, float *angle) {
  const Quat n = quaternion_normalize(q);
  *angle = 2.f * std::acos(clamp(n.w, -1.f, 1.f));
  const float s = std::sqrt(std::max(0.f, 1.f - n.w * n.w));
  *axis = s < 1e-6f ? Vec3{1, 0, 0} : Vec3{n.x / s, n.y / s, n.z / s};
}
inline Quat quaternion_from_euler(float pitch, float yaw, float roll) {
  const float x0 = std::cos(pitch * 0.5f), x1 = std::sin(pitch * 0.5f);
  const float y0 = std::cos(yaw * 0.5f), y1 = std::sin(yaw * 0.5f);
  const float z0 = std::cos(roll * 0.5f), z1 = std::sin(roll * 0.5f);
  return {x1 * y0 * z0 - x0 * y1 * z1, x0 * y1 * z0 + x1 * y0 * z1,
          x0 * y0 * z1 - x1 * y1 * z0, x0 * y0 * z0 + x1 * y1 * z1};
}
// Returns {roll, pitch, yaw} (raylib QuaternionToEuler order).
inline Vec3 quaternion_to_euler(Quat q) {
  const float x0 = 2.f * (q.w * q.x + q.y * q.z);
  const float x1 = 1.f - 2.f * (q.x * q.x + q.y * q.y);
  const float roll = std::atan2(x0, x1);
  float y0 = 2.f * (q.w * q.y - q.z * q.x);
  y0 = clamp(y0, -1.f, 1.f);
  const float pitch = std::asin(y0);
  const float z0 = 2.f * (q.w * q.z + q.x * q.y);
  const float z1 = 1.f - 2.f * (q.y * q.y + q.z * q.z);
  const float yaw = std::atan2(z0, z1);
  return {roll, pitch, yaw};
}
inline MatrixType quaternion_to_matrix(Quat q) {
  const Quat n = quaternion_normalize(q);
  const float x = n.x, y = n.y, z = n.z, w = n.w;
  MatrixType r;
  r.m0 = 1 - 2 * (y * y + z * z);
  r.m1 = 2 * (x * y + z * w);
  r.m2 = 2 * (x * z - y * w);
  r.m3 = 0;
  r.m4 = 2 * (x * y - z * w);
  r.m5 = 1 - 2 * (x * x + z * z);
  r.m6 = 2 * (y * z + x * w);
  r.m7 = 0;
  r.m8 = 2 * (x * z + y * w);
  r.m9 = 2 * (y * z - x * w);
  r.m10 = 1 - 2 * (x * x + y * y);
  r.m11 = 0;
  r.m12 = 0;
  r.m13 = 0;
  r.m14 = 0;
  r.m15 = 1;
  return r;
}
inline Quat quaternion_from_matrix(MatrixType m) {
  const float four_w = m.m0 + m.m5 + m.m10;
  const float four_x = m.m0 - m.m5 - m.m10;
  const float four_y = m.m5 - m.m0 - m.m10;
  const float four_z = m.m10 - m.m0 - m.m5;
  int biggest = 0;
  float biggest_val = four_w;
  if (four_x > biggest_val) { biggest_val = four_x; biggest = 1; }
  if (four_y > biggest_val) { biggest_val = four_y; biggest = 2; }
  if (four_z > biggest_val) { biggest_val = four_z; biggest = 3; }
  const float bv = std::sqrt(biggest_val + 1.f) * 0.5f;
  const float mult = 0.25f / bv;
  Quat q;
  switch (biggest) {
  case 0:
    q.w = bv;
    q.x = (m.m6 - m.m9) * mult;
    q.y = (m.m8 - m.m2) * mult;
    q.z = (m.m1 - m.m4) * mult;
    break;
  case 1:
    q.x = bv;
    q.w = (m.m6 - m.m9) * mult;
    q.y = (m.m1 + m.m4) * mult;
    q.z = (m.m8 + m.m2) * mult;
    break;
  case 2:
    q.y = bv;
    q.w = (m.m8 - m.m2) * mult;
    q.x = (m.m1 + m.m4) * mult;
    q.z = (m.m9 + m.m6) * mult;
    break;
  default:
    q.z = bv;
    q.w = (m.m1 - m.m4) * mult;
    q.x = (m.m8 + m.m2) * mult;
    q.y = (m.m9 + m.m6) * mult;
    break;
  }
  return q;
}
inline Quat quaternion_from_vector3_to_vector3(Vec3 from, Vec3 to) {
  const Vec3 f = vector3_normalize(from);
  const Vec3 t = vector3_normalize(to);
  const float dot = vector3_dot_product(f, t);
  if (dot < -0.999999f) {
    Vec3 axis = vector3_cross_product({1, 0, 0}, f);
    if (vector3_length_sqr(axis) < 1e-6f)
      axis = vector3_cross_product({0, 1, 0}, f);
    return quaternion_from_axis_angle(axis, PI);
  }
  const Vec3 axis = vector3_cross_product(f, t);
  return quaternion_normalize({axis.x, axis.y, axis.z, 1.f + dot});
}
inline Vec3 quaternion_transform(Quat q, Vec3 v) {
  return vector3_rotate_by_quaternion(v, q);
}

inline Vec3 vector3_rotate_by_quaternion(Vec3 v, Quat q) {
  const Vec3 qv{q.x, q.y, q.z};
  const Vec3 t = vector3_scale(vector3_cross_product(qv, v), 2.f);
  return vector3_add(v, vector3_add(vector3_scale(t, q.w),
                                    vector3_cross_product(qv, t)));
}

inline Vec3 vector3_unproject(Vec3 source, MatrixType projection,
                              MatrixType view) {
  const MatrixType inv = matrix_invert(matrix_multiply(view, projection));
  Vec4 p{source.x, source.y, source.z, 1.f};
  Vec4 r{inv.m0 * p.x + inv.m4 * p.y + inv.m8 * p.z + inv.m12 * p.w,
         inv.m1 * p.x + inv.m5 * p.y + inv.m9 * p.z + inv.m13 * p.w,
         inv.m2 * p.x + inv.m6 * p.y + inv.m10 * p.z + inv.m14 * p.w,
         inv.m3 * p.x + inv.m7 * p.y + inv.m11 * p.z + inv.m15 * p.w};
  return r.w != 0.f ? Vec3{r.x / r.w, r.y / r.w, r.z / r.w} : Vec3{0, 0, 0};
}

// --- Legacy short names (existing consumers; semantics preserved) ---

inline Quat quat_identity() { return quaternion_identity(); }
inline Quat quat_axis_angle(Vec3 axis, float radians) {
  return quaternion_from_axis_angle(axis, radians);
}
inline Mat4 mat4_identity() { return matrix_identity(); }
inline Vec3 lerp(Vec3 a, Vec3 b, float t) { return vector3_lerp(a, b, t); }
inline float dot(Vec3 a, Vec3 b) { return vector3_dot_product(a, b); }
inline Vec3 cross(Vec3 a, Vec3 b) { return vector3_cross_product(a, b); }
inline Quat normalize(Quat q) { return quaternion_normalize(q); }
inline Quat multiply(Quat a, Quat b) {
  return quaternion_normalize(quaternion_multiply(a, b));
}
inline Vec3 rotate(Quat q, Vec3 v) {
  return vector3_rotate_by_quaternion(v, quaternion_normalize(q));
}
inline Quat slerp(Quat a, Quat b, float t) {
  return quaternion_slerp(quaternion_normalize(a), quaternion_normalize(b), t);
}
// Legacy order: multiply(a, b) composes b after a (raylib MatrixMultiply
// with swapped operands, as before). New code should use matrix_multiply.
inline Mat4 multiply(const Mat4 &a, const Mat4 &b) {
  return matrix_multiply(b, a);
}
inline Vec3 transform_point(const Mat4 &m, Vec3 p) {
  return vector3_transform(p, m);
}
inline Vec3 translation_of(const Mat4 &m) { return {m.m12, m.m13, m.m14}; }

struct TRS {
  Vec3 pos{};
  Quat rot{0.f, 0.f, 0.f, 1.f};
  Vec3 scale{1.f, 1.f, 1.f};
};

inline Mat4 to_mat4(const TRS &t) {
  const Mat4 s = matrix_scale(t.scale.x, t.scale.y, t.scale.z);
  const Mat4 r = quaternion_to_matrix(quaternion_normalize(t.rot));
  const Mat4 tr = matrix_translate(t.pos.x, t.pos.y, t.pos.z);
  return matrix_multiply(s, matrix_multiply(r, tr));
}

// Euler-degrees compose (R-118): scale, then Z/X/Y rotations,
// then translation. Rotation order matches the effect-uniforms
// convention (scale * Rz * Rx * Ry, translation stamped last).
inline MatrixType matrix_compose(Vec3 pos, Vec3 euler_deg, Vec3 scale) {
  MatrixType m = matrix_multiply(
      matrix_scale(scale.x, scale.y, scale.z),
      matrix_multiply(matrix_rotate_z(euler_deg.z * DEG2RAD),
                      matrix_multiply(matrix_rotate_x(euler_deg.x * DEG2RAD),
                                      matrix_rotate_y(euler_deg.y * DEG2RAD))));
  m.m12 = pos.x;
  m.m13 = pos.y;
  m.m14 = pos.z;
  return m;
}

} // namespace afterhours
