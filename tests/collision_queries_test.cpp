// Collision queries: afterhours::check_collision_* must agree with
// raylib's CheckCollision* on the raylib backend (the oracle), edge
// cases included. The implementations are backend-free math in
// drawing_helpers.h, so agreement here pins the semantics everywhere.

#include <cmath>
#include <cstdio>

#include "../src/drawing_helpers.h"

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

int main() {
  const RectangleType rec{10, 20, 30, 40};

  // Point in rect: raylib is half-open on the max edges.
  check(check_collision_point_rec({10, 20}, rec), "top-left corner inside");
  check(check_collision_point_rec({39.9f, 59.9f}, rec), "near max inside");
  check(!check_collision_point_rec({40, 30}, rec), "max x edge outside");
  check(!check_collision_point_rec({20, 60}, rec), "max y edge outside");
  check(!check_collision_point_rec({9.9f, 30}, rec), "left of rect outside");
  for (float x = 5; x < 50; x += 2.5f)
    for (float y = 15; y < 70; y += 2.5f)
      check(check_collision_point_rec({x, y}, rec) ==
                raylib::CheckCollisionPointRec({x, y}, rec),
            "point_rec agrees with raylib");

  check(check_collision_point_circle({3, 4}, {0, 0}, 5.f),
        "point on circle rim inside");
  check(!check_collision_point_circle({4, 4}, {0, 0}, 5.f),
        "point past rim outside");
  check(check_collision_circles({0, 0}, 5, {10, 0}, 5), "touching circles hit");
  check(!check_collision_circles({0, 0}, 5, {11, 0}, 5), "apart circles miss");
  check(check_collision_circle_rec({45, 40}, 5, rec), "circle overlaps rec");
  check(!check_collision_circle_rec({46, 40}, 5, rec), "circle misses rec");
  check(check_collision_circle_rec({25, 40}, 1, rec), "circle inside rec");
  for (float x = 0; x < 60; x += 3.1f)
    check(check_collision_circle_rec({x, 40}, 7, rec) ==
              raylib::CheckCollisionCircleRec({x, 40}, 7, rec),
          "circle_rec agrees with raylib");

  check(check_collision_circle_line({5, 3}, 3, {0, 0}, {10, 0}),
        "circle touching line hits");
  check(!check_collision_circle_line({5, 4}, 3, {0, 0}, {10, 0}),
        "circle above line misses");
  check(check_collision_point_line({5, 1}, {0, 0}, {10, 0}, 2.f),
        "point within threshold of line");
  check(!check_collision_point_line({5, 2}, {0, 0}, {10, 0}, 1.f),
        "point past threshold misses");
  check(check_collision_point_line({5, 1}, {0, 0}, {10, 0}, 1.f) ==
            raylib::CheckCollisionPointLine({5, 1}, {0, 0}, {10, 0}, 1),
        "point_line boundary agrees with raylib");

  const Vector2Type tri[3] = {{0, 0}, {10, 0}, {0, 10}};
  check(check_collision_point_triangle({2, 2}, tri[0], tri[1], tri[2]),
        "inside triangle");
  check(!check_collision_point_triangle({8, 8}, tri[0], tri[1], tri[2]),
        "outside triangle");
  check(check_collision_point_triangle({2, 2}, tri[2], tri[1], tri[0]),
        "winding order does not matter");

  const Vector2Type poly[4] = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};
  check(check_collision_point_poly({5, 5}, poly, 4), "inside square poly");
  check(!check_collision_point_poly({15, 5}, poly, 4), "outside square poly");
  check(!check_collision_point_poly({5, 5}, poly, 2), "degenerate poly misses");

  Vector2Type hit{};
  check(check_collision_lines({0, 0}, {10, 10}, {0, 10}, {10, 0}, &hit),
        "crossing lines hit");
  check(std::abs(hit.x - 5) < 0.01f && std::abs(hit.y - 5) < 0.01f,
        "crossing point is the centre");
  Vector2Type rhit{};
  const bool rhit_ok = raylib::CheckCollisionLines(
      {0, 0}, {10, 10}, {0, 10}, {10, 0}, &rhit);
  check(rhit_ok && std::abs(rhit.x - hit.x) < 0.01f,
        "lines agree with raylib");
  check(!check_collision_lines({0, 0}, {10, 0}, {0, 5}, {10, 5}),
        "parallel lines miss");
  check(check_collision_lines({0, 0}, {10, 0}, {10, 0}, {10, 10}),
        "endpoint touch hits");

  check(check_collision_spheres({0, 0, 0}, 5, {10, 0, 0}, 5),
        "touching spheres hit");
  check(!check_collision_spheres({0, 0, 0}, 5, {0, 11, 0}, 5),
        "apart spheres miss");
  const BoundingBoxType a{{0, 0, 0}, {10, 10, 10}};
  const BoundingBoxType b{{10, 0, 0}, {20, 10, 10}};
  const BoundingBoxType c{{11, 0, 0}, {20, 10, 10}};
  check(check_collision_boxes(a, b), "face-touching boxes hit");
  check(!check_collision_boxes(a, c), "separated boxes miss");
  check(check_collision_boxes(a, b) ==
            raylib::CheckCollisionBoxes(a, b),
        "boxes agree with raylib");
  check(check_collision_box_sphere(a, {15, 5, 5}, 5), "sphere touches box");
  check(!check_collision_box_sphere(a, {16, 5, 5}, 5), "sphere misses box");

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}
