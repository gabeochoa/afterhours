#include <afterhours/src/skeletal.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

static int checks_run = 0, checks_passed = 0;
static void check(bool c, const std::string &w) {
  checks_run++;
  if (c) checks_passed++; else fprintf(stderr, "  FAIL: %s\n", w.c_str());
}
static bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }
static bool near3(afterhours::skeletal::Vec3 a, afterhours::skeletal::Vec3 b) {
  return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z);
}

int main() {
  using namespace afterhours::skeletal;
  const float half_pi = 1.57079632679f;

  {
    Skeleton sk; sk.parent = {-1, 0, 1};
    Pose pose = bind_pose(3);
    pose.local[0].pos = {1, 0, 0}; pose.local[1].pos = {1, 0, 0};
    pose.local[2].pos = {1, 0, 0};
    std::vector<Mat4> world; compute_world(sk, pose, world);
    check(near3(translation_of(world[0]), {1, 0, 0}), "root world pos");
    check(near3(translation_of(world[1]), {2, 0, 0}), "child world pos");
    check(near3(translation_of(world[2]), {3, 0, 0}), "grandchild world pos");
    check(near3(transform_point(world[2], {0, 0, 0}), {3, 0, 0}), "origin maps");
  }
  {
    Skeleton sk; sk.parent = {-1, 0};
    Pose pose = bind_pose(2);
    pose.local[0].rot = quat_axis_angle({0, 0, 1}, half_pi);
    pose.local[1].pos = {1, 0, 0};
    std::vector<Mat4> world; compute_world(sk, pose, world);
    check(near3(translation_of(world[1]), {0, 1, 0}), "rotated child world pos");
    check(near3(rotate(pose.local[0].rot, {1, 0, 0}), {0, 1, 0}), "quat rotate");
  }
  {
    Quat mid = slerp(quat_identity(), quat_axis_angle({0, 0, 1}, half_pi),
                     0.5f);
    const float d = 0.70710678118f;
    check(near3(rotate(mid, {1, 0, 0}), {d, d, 0}), "slerp midpoint");
    check(near3(rotate(slerp(quat_identity(), quat_axis_angle({0, 0, 1}, half_pi), 0.f), {1, 0, 0}), {1, 0, 0}), "slerp t=0");
  }
  {
    Skeleton sk; sk.parent = {-1};
    TRS bind; bind.pos = {1, 0, 0};
    sk.inverse_bind = {to_mat4(TRS{{-1, 0, 0}, quat_identity(), {1, 1, 1}})};
    Pose pose = bind_pose(1); pose.local[0].pos = {2, 0, 0};
    std::vector<Mat4> world, skin;
    compute_world(sk, pose, world); compute_skinning(sk, world, skin);
    check(near3(transform_point(skin[0], {1, 2, 3}), {2, 2, 3}), "skin = multiply(world, invbind)");
    check(near3(translation_of(skin[0]), {1, 0, 0}), "skin translation");
  }
  {
    Clip clip; clip.duration = 1.f; clip.joints.resize(2);
    clip.joints[0].pos = {{0.f, 1.f}, {{0, 0, 0}, {2, 0, 0}}};
    clip.joints[0].rot = {{0.f, 1.f},
                          {quat_identity(), quat_axis_angle({0, 0, 1}, half_pi)}};
    Pose pose = bind_pose(2); pose.local[1].pos = {9, 9, 9};
    sample(clip, 0.5f, pose);
    check(near3(pose.local[0].pos, {1, 0, 0}), "clip pos midpoint");
    const float d = 0.70710678118f;
    check(near3(rotate(pose.local[0].rot, {1, 0, 0}), {d, d, 0}), "clip rot midpoint");
    check(near3(pose.local[1].pos, {9, 9, 9}), "untracked joint keeps base");
    Pose end = bind_pose(2); sample(clip, 5.f, end);
    check(near3(end.local[0].pos, {2, 0, 0}), "clip clamps past last key");
  }
  {
    // A track whose times outrun its values samples its last paired key
    // instead of reading past the values.
    Vec3Track mismatched{{0.f, 1.f, 2.f, 3.f}, {{0, 0, 0}, {10, 0, 0}}};
    check(near3(sample(mismatched, 3.f, Vec3{99, 99, 99}), {10, 0, 0}),
          "track with extra times clamps to its last paired key");
    Vec3Track extra_values{{0.f, 1.f}, {{0, 0, 0}, {10, 0, 0}, {20, 0, 0}}};
    check(near3(sample(extra_values, 1.f, Vec3{}), {10, 0, 0}),
          "track with extra values stops at its last time");
  }
  printf("%s: %d/%d checks passed\n", checks_passed == checks_run ? "PASS" : "FAIL",
         checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
