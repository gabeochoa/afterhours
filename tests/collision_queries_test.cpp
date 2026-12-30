// Collision queries: afterhours::check_collision_* must agree with
// raylib's CheckCollision* on the raylib backend (the oracle), edge
// cases included. The implementations are backend-free math in
// drawing_helpers.h, so agreement here pins the semantics everywhere.

#include <cmath>
#include <cstdio>

#include "../src/drawing_helpers.h"
#include "../src/plugins/collision.h"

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

struct CollisionTestTransform : BaseComponent {
  vec2 position{0.f, 0.f};
  vec2 size{10.f, 10.f};
  vec2 velocity{0.f, 0.f};
  collision::CollisionConfig collision_config{};
};

static void configure_collision(
    collision::UpdateCollidingEntities<CollisionTestTransform> &sys) {
  sys.config.get_collision_scalar = [] { return 1.f; };
  sys.config.get_max_speed = [] { return 1000.f; };
  sys.callbacks.normalize_vec = vector2_normalize;
  sys.callbacks.dot_product = vector2_dot_product;
  sys.callbacks.vector_length = vector2_length;
  sys.callbacks.check_overlap = [](const CollisionTestTransform &,
                                   const CollisionTestTransform &) {
    return true;
  };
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

  {
    collision::UpdateCollidingEntities<CollisionTestTransform> sys;
    configure_collision(sys);

    EntityCollection ec;
    Entity &first = ec.createEntity();
    Entity &skipped = ec.createEntity();
    auto &first_t = first.addComponent<CollisionTestTransform>();
    auto &skipped_t = skipped.addComponent<CollisionTestTransform>();
    first_t.velocity = {10.f, 0.f};
    skipped_t.position = {8.f, 0.f};
    const int skipped_id = skipped.id;
    sys.callbacks.should_skip_entity =
        [skipped_id](const Entity &e) { return e.id == skipped_id; };
    sys.collidables = {first, skipped};
    sys.for_each_with(first, first_t, 1.f);
    check(first_t.position.x == 0.f && first_t.velocity.x == 10.f &&
              skipped_t.position.x == 8.f,
          "should_skip_entity also skips the other body");

    CollisionTestTransform a, b;
    b.position = {8.f, 0.f};
    sys.positional_correction(a, b, vec2{1.f, 0.f}, 0.2f);
    check(std::abs(a.position.x + 0.1f) < 1e-6f &&
              std::abs(b.position.x - 8.1f) < 1e-6f,
          "positional correction splits the actual penetration depth");

    a.position = {0.f, 0.f};
    b.position = {8.f, 0.f};
    a.velocity = {10.f, 0.f};
    b.velocity = {0.f, 10.f};
    a.collision_config = {.mass = 1.f, .friction = 1.f, .restitution = 0.f};
    b.collision_config = a.collision_config;
    sys.resolve_collision(a, b, 1.f);
    check(std::abs(a.velocity.y - 5.f) < 1e-6f &&
              std::abs(b.velocity.y - 5.f) < 1e-6f,
          "friction removes tangential relative velocity");
  }

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}
