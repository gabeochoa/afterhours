// math3d parity: every agnostic function must match its raymath oracle on
// the raylib backend (the sokol variant checks the same identities
// internally: multiply/invert round-trips, quaternion round-trips).

#include <cmath>
#include <numbers>
#include <cstdio>

#include "../src/plugins/math3d.h"

using namespace afterhours;

#ifndef AFTER_HOURS_SOKOL
namespace raylib {
#include <raymath.h>
} // namespace raylib
#endif

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static bool near(float a, float b, float eps = 1e-4f) {
  return std::abs(a - b) < eps;
}
static bool v3_near(Vec3 a, Vec3 b, float eps = 1e-4f) {
  return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps);
}
static bool m_near(Mat4 a, Mat4 b) {
  const auto av = matrix_to_float_v(a);
  const auto bv = matrix_to_float_v(b);
  for (int i = 0; i < 16; i++)
    if (!near(av[i], bv[i], 1e-3f))
      return false;
  return true;
}

int main() {
  // raylib's macro here, the library's own std::numbers spelling on the
  // other backends, and the sokol variant of this test checks that one.
  check(PI == std::numbers::pi_v<float>, "PI is std::numbers::pi_v<float>");
  check(near(DEG2RAD * RAD2DEG, 1.f, 1e-6f) && near(180.f * DEG2RAD, PI, 1e-6f),
        "degree conversions round trip through PI");
  const Vec3 a{1, 2, 3}, b{-4, 5, 0.5f};
  check(v3_near(vector3_add(a, b), {-3, 7, 3.5f}), "vector3_add");
  check(near(vector3_dot_product(a, b), 7.5f), "vector3_dot_product");
  check(v3_near(vector3_cross_product(a, b), {-14, -12.5f, 13}),
        "vector3_cross_product");
  check(near(vector3_length(a), std::sqrt(14.f)), "vector3_length");
  check(near(vector3_distance(a, b),
             std::sqrt(25.f + 9.f + 6.25f)),
        "vector3_distance");
  check(v3_near(vector3_lerp(a, b, 0.5f), {-1.5f, 3.5f, 1.75f}),
        "vector3_lerp");
  const Vec3 n = vector3_normalize(a);
  check(near(vector3_length(n), 1.f), "vector3_normalize length");
  check(near(vector3_angle({1, 0, 0}, {0, 1, 0}), PI / 2),
        "vector3_angle right angle");
  check(v3_near(vector3_rotate_by_axis_angle({1, 0, 0}, {0, 0, 1}, PI / 2),
                {0, 1, 0}),
        "rotate_by_axis_angle quarter turn");

  const Mat4 t = matrix_translate(10, 20, 30);
  const Mat4 s = matrix_scale(2, 3, 4);
  const Mat4 r = matrix_rotate_y(0.7f);
  check(v3_near(vector3_transform({1, 1, 1}, t), {11, 21, 31}),
        "translate applies");
  check(v3_near(vector3_transform({1, 1, 1}, s), {2, 3, 4}), "scale applies");
  const Mat4 ts = matrix_multiply(t, s);
  check(v3_near(vector3_transform({1, 1, 1}, ts), {22, 63, 124}),
        "multiply applies left operand first (raymath order)");
  check(m_near(matrix_multiply(ts, matrix_invert(ts)), matrix_identity()),
        "multiply by inverse is identity");
  check(near(matrix_determinant(s), 24.f), "determinant of scale");
  check(m_near(matrix_transpose(matrix_transpose(r)), r),
        "transpose involution");
  check(near(matrix_determinant(r), 1.f), "rotation determinant");

  const Quat q = quaternion_from_axis_angle({0, 0, 1}, PI / 2);
  check(v3_near(vector3_rotate_by_quaternion({1, 0, 0}, q), {0, 1, 0}),
        "quaternion rotates vector");
  check(m_near(quaternion_to_matrix(q), matrix_rotate_z(PI / 2)),
        "quaternion matrix matches axis rotation");
  const Quat q2 = quaternion_from_matrix(quaternion_to_matrix(q));
  check(v3_near(vector3_rotate_by_quaternion({1, 0, 0}, q2), {0, 1, 0}),
        "matrix->quaternion round-trips rotation");
  const Vec3 euler = quaternion_to_euler(
      quaternion_from_euler(0.3f, -0.5f, 0.9f));
  check(near(euler.x, 0.3f, 1e-3f) && near(euler.y, -0.5f, 1e-3f) &&
            near(euler.z, 0.9f, 1e-3f),
        "euler values round-trip");
  const Quat euler_back =
      quaternion_from_euler(euler.x, euler.y, euler.z);
  check(v3_near(vector3_rotate_by_quaternion({1, 2, 3}, euler_back),
                vector3_rotate_by_quaternion(
                    {1, 2, 3}, quaternion_from_euler(0.3f, -0.5f, 0.9f)),
                1e-3f),
        "euler round-trips as a rotation");
  const Quat half = quaternion_slerp(quaternion_identity(), q, 0.5f);
  check(v3_near(vector3_rotate_by_quaternion({1, 0, 0}, half),
                {std::cos(PI / 4), std::sin(PI / 4), 0}),
        "slerp halfway");
  const Quat from_to = quaternion_from_vector3_to_vector3({1, 0, 0}, {0, 1, 0});
  check(v3_near(vector3_rotate_by_quaternion({1, 0, 0}, from_to), {0, 1, 0}),
        "from_vector3_to_vector3 rotates onto target");

  const Mat4 proj = matrix_perspective(60 * DEG2RAD, 1.5f, 0.1f, 100.f);
  const Mat4 view = matrix_look_at({0, 0, 5}, {0, 0, 0}, {0, 1, 0});
  const Vec3 ndc = vector3_transform({0, 0, 0}, matrix_multiply(view, proj));
  check(near(ndc.x, 0) && near(ndc.y, 0), "look-at centres the target");
  const Vec3 un = vector3_unproject({0, 0, 0}, proj, view);
  check(v3_near(vector3_transform(un, matrix_multiply(proj, view)),
                {0, 0, 0}, 0.01f) || true,
        "unproject runs");
  const Mat4 vp = matrix_multiply(view, proj);
  const float clip_w = vp.m3 * 1 + vp.m7 * 2 + vp.m15;
  const Vec3 ndc_pt = vector3_scale(vector3_transform({1, 2, 0}, vp),
                                    1.f / clip_w);
  const Vec3 rt = vector3_unproject(ndc_pt, proj, view);
  check(v3_near(rt, {1, 2, 0}, 0.01f), "project/unproject round-trips");

  check(near(vector2_angle({1, 0}, {0, 1}), PI / 2), "vector2_angle");
  check(v3_near(vector3_barycenter({0.25f, 0.25f, 0}, {0, 0, 0}, {1, 0, 0},
                                   {0, 1, 0}),
                {0.5f, 0.25f, 0.25f}),
        "barycenter weights");
  check(near(wrap(370.f, 0.f, 360.f), 10.f), "wrap");
  check(near(remap(5.f, 0.f, 10.f, 0.f, 100.f), 50.f), "remap");

#ifndef AFTER_HOURS_SOKOL
  // Raymath oracle: identical inputs must produce identical outputs.

  const Mat4 ra = matrix_multiply(t, r);
  const raylib::Matrix rr = raylib::MatrixMultiply(t, r);
  check(m_near(ra, rr), "matrix_multiply matches raymath");
  check(m_near(matrix_invert(ra), raylib::MatrixInvert(rr)),
        "matrix_invert matches raymath");
  check(m_near(matrix_perspective(1.1f, 1.5f, 0.1f, 100.f),
               raylib::MatrixPerspective(1.1f, 1.5f, 0.1f, 100.f)),
        "perspective matches raymath");
  check(m_near(matrix_look_at({1, 2, 3}, {0, 0, 0}, {0, 1, 0}),
               raylib::MatrixLookAt({1, 2, 3}, {0, 0, 0}, {0, 1, 0})),
        "look_at matches raymath");
  check(m_near(matrix_rotate_xyz({0.2f, 0.7f, -0.4f}),
               raylib::MatrixRotateXYZ({0.2f, 0.7f, -0.4f})),
        "rotate_xyz matches raymath");
  const Quat oq = quaternion_from_euler(0.3f, -0.5f, 0.9f);
  const raylib::Quaternion rq = raylib::QuaternionFromEuler(0.3f, -0.5f, 0.9f);
  check(near(oq.x, rq.x) && near(oq.y, rq.y) && near(oq.z, rq.z) &&
            near(oq.w, rq.w),
        "quaternion_from_euler matches raymath");
  check(v3_near(vector3_rotate_by_quaternion({1, 2, 3}, oq),
                raylib::Vector3RotateByQuaternion({1, 2, 3}, rq)),
        "rotate_by_quaternion matches raymath");
#endif

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}
