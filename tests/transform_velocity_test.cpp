// The standard Transform/HasVelocity: the step, what prev is for, and
// proof the collision and attachment code that already exists can use
// them, which is the whole reason to have one type instead of a fifth.
#define FMT_HEADER_ONLY
#include <fmt/format.h>
#include <afterhours/ah.h>
#include <afterhours/src/plugins/collision.h>
#include <afterhours/src/plugins/transform.h>
#include <afterhours/src/plugins/trigger_volume.h>

#include <cmath>
#include <cstdio>

using namespace afterhours;
static int checks = 0, failures = 0;
static void check(bool c, const char *what) {
  checks++;
  if (!c) { failures++; std::printf("  FAIL: %s\n", what); }
}
static bool near(float a, float b, float eps = 0.001f) {
  return std::fabs(a - b) < eps;
}

static void test_defaults_and_step() {
  Transform t;
  check(t.position.x == 0 && t.prev.x == 0 && t.size.x == 0, "place defaults");
  check(t.scale.x == 1 && t.scale.y == 1, "scale is one, not zero");
  check(t.angle_deg == 0 && t.angle_prev == 0, "angle defaults");
  HasVelocity v;
  check(v.speed() == 0 && v.angular_velocity_deg == 0, "velocity defaults");

  Transform ball(Vector2Type{10, 20}, Vector2Type{8, 8});
  check(ball.prev.x == 10 && ball.prev.y == 20,
        "a spawned transform has no trail behind it");
  check(ball.rect().width == 8 && ball.center().x == 14, "kart's rect and center");
  Transform from_rect(RectangleType{1, 2, 3, 4});
  check(from_rect.position.y == 2 && from_rect.size.y == 4 && from_rect.prev.x == 1,
        "from a rectangle");

  HasVelocity moving(Vector2Type{100, -50});
  moving.angular_velocity_deg = 90;
  check(near(moving.speed(), 111.803f, 0.01f), "speed");
  transform::step(ball, moving, 0.1f);
  check(near(ball.position.x, 20) && near(ball.position.y, 15), "step moves it");
  check(ball.prev.x == 10 && ball.prev.y == 20, "prev is where it was");
  check(near(ball.angle_deg, 9) && ball.angle_prev == 0, "angle steps too");

  transform::step(ball, moving, 0.f);
  check(near(ball.position.x, 20) && ball.prev.x == 10,
        "a zero dt doesn't collapse the segment collision is about to test");
  transform::step(ball, moving, -1.f);
  check(ball.prev.x == 10, "neither does a negative one");

  check(ball.interpolated_position(0.f).x == 10, "alpha 0 is prev");
  check(near(ball.interpolated_position(1.f).x, 20), "alpha 1 is position");
  check(near(ball.interpolated_position(0.5f).x, 15) &&
            near(ball.interpolated_position(0.5f).y, 17.5f),
        "halfway");
  check(near(ball.interpolated_position(4.f).x, 20), "alpha clamps");

  ball.angle_prev = 350;
  ball.angle_deg = 10;
  check(near(ball.interpolated_angle_deg(0.5f), 360),
        "350 to 10 goes through 0, not back through 180");
  ball.angle_prev = 10;
  ball.angle_deg = 350;
  check(near(ball.interpolated_angle_deg(0.5f), 0), "and the other way");

  ball.teleport(Vector2Type{500, 500});
  check(ball.prev.x == 500 && ball.position.x == 500,
        "a teleport leaves no segment across the map");
  ball.teleport(Pose2D{1, 2, 45});
  check(ball.angle_deg == 45 && ball.angle_prev == 45 && ball.pose().angle_deg == 45,
        "posing from attachment's type");
}

static void test_3d() {
  Transform3D t;
  check(t.scale.z == 1 && t.rotation.w == 1 && t.rotation_prev.w == 1,
        "3D scale and rotation default to identity");
  check(t.trs().scale.x == 1 && t.trs().rot.w == 1, "trs hands over TRS");

  Transform3D ship(Vector3Type{0, 0, 0}, Vector3Type{2, 2, 2});
  HasVelocity3D v(Vector3Type{10, 0, -20});
  v.angular_velocity = {0, PI / 2, 0}; // a quarter turn a second about Y
  transform::step(ship, v, 1.f);
  check(near(ship.position.x, 10) && near(ship.position.z, -20), "3D step");
  check(ship.prev.x == 0 && ship.rotation_prev.w == 1, "3D prev");
  const Vector3Type facing = rotate(ship.rotation, Vector3Type{0, 0, -1});
  std::printf("  after a quarter turn about Y, forward is (%.2f %.2f %.2f)\n",
              facing.x, facing.y, facing.z);
  check(near(std::fabs(facing.x), 1) && near(facing.z, 0),
        "a second of it really is a quarter turn");
  const TRS mid = ship.interpolated_trs(0.5f);
  check(near(mid.pos.x, 5) && near(mid.pos.z, -10), "3D interpolation");
  const Vector3Type half = rotate(mid.rot, Vector3Type{0, 0, -1});
  check(near(std::fabs(half.x), 0.7071f) && near(std::fabs(half.z), 0.7071f),
        "and the rotation slerps rather than snapping");
  ship.teleport(TRS{{9, 9, 9}, {0, 0, 0, 1}, {2, 2, 2}});
  check(ship.prev.x == 9 && ship.scale.x == 2 && ship.rotation.w == 1,
        "teleport from TRS");
}

static void test_systems_and_attachment() {
  EntityCollection ec;
  EntityHelper::set_default_collection(&ec);
  Entity &mover = ec.createEntity();
  mover.addComponent<Transform>(Vector2Type{0, 0}, Vector2Type{4, 4});
  mover.addComponent<HasVelocity>(Vector2Type{60, 0});
  Entity &scenery = ec.createEntity();
  scenery.addComponent<Transform>(Vector2Type{9, 9});
  Entity &ship = ec.createEntity();
  ship.addComponent<Transform3D>(Vector3Type{0, 0, 0});
  ship.addComponent<HasVelocity3D>(Vector3Type{0, 30, 0});
  ec.merge_entity_arrays();

  SystemManager sm;
  PluginContext ctx(sm, ec);
  TransformPlugin{.integrate_2d = true, .integrate_3d = true}.install(ctx);
  sm.tick_all(ec.get_entities_for_mod(), 0.5f);
  check(near(mover.get<Transform>().position.x, 30), "the system moves movers");
  check(scenery.get<Transform>().position.x == 9,
        "and a transform without velocity stays put");
  check(near(ship.get<Transform3D>().position.y, 15), "3D system too");

  // Attachment keeps its own HasPose2D; pose() is the one line between them.
  Entity &parent = ec.createEntity();
  parent.addComponent<Transform>(Vector2Type{100, 50});
  parent.get<Transform>().angle_deg = 90;
  parent.addComponent<HasPose2D>(parent.get<Transform>().pose());
  Entity &child = ec.createEntity();
  ec.merge_entity_arrays();
  check(attachment::attach(ec, child, parent, {10, 0, 0}), "attach a child");
  const auto world = attachment::world_pose(ec, child);
  check(world && near(world->x, 100) && near(world->y, 60),
        "a transform's pose drives the attachment maths");
  EntityHelper::set_default_collection(nullptr);
}

// The point of the exercise: the collision plugin, which used to need a
// game type with velocity and collision_config embedded in it.
static void test_collision_uses_the_standard_components() {
  EntityCollection ec;
  EntityHelper::set_default_collection(&ec);
  auto make = [&](Vector2Type pos, Vector2Type vel, bool collidable) -> Entity & {
    Entity &e = ec.createEntity();
    e.addComponent<Transform>(pos, Vector2Type{10, 10});
    if (collidable) {
      e.addComponent<HasVelocity>(vel);
      e.addComponent<collision::HasCollisionConfig>(
          collision::CollisionConfig{1.f, 0.f, 0.8f});
    }
    return e;
  };
  Entity &a = make({0, 0}, {50, 0}, true);
  Entity &b = make({8, 0}, {-50, 0}, true);
  Entity &wall = make({100, 0}, {}, false);
  ec.merge_entity_arrays();

  auto sys = std::make_unique<collision::UpdateCollidingEntities<Transform>>();
  sys->config.get_collision_scalar = [] { return 100.f; };
  sys->config.get_max_speed = [] { return 500.f; };
  sys->callbacks.normalize_vec = [](const vec2 &v) {
    const float l = std::sqrt(v.x * v.x + v.y * v.y);
    return l < 0.0001f ? vec2{0, 0} : vec2{v.x / l, v.y / l};
  };
  sys->callbacks.dot_product = [](const vec2 &x, const vec2 &y) {
    return x.x * y.x + x.y * y.y;
  };
  sys->callbacks.vector_length = [](const vec2 &v) {
    return std::sqrt(v.x * v.x + v.y * v.y);
  };
  // No get_speed: it only ever saw the transform, so it can't answer here.
  sys->callbacks.check_overlap = [](const Transform &x, const Transform &y) {
    return x.position.x < y.position.x + y.size.x &&
           x.position.x + x.size.x > y.position.x &&
           x.position.y < y.position.y + y.size.y &&
           x.position.y + x.size.y > y.position.y;
  };
  SystemManager sm;
  sm.register_update_system(std::move(sys));
  const float before_a = a.get<HasVelocity>().velocity.x;
  const float before_b = b.get<HasVelocity>().velocity.x;
  sm.tick_all(ec.get_entities_for_mod(), 1.f / 60.f);
  std::printf("  head-on: a %.1f -> %.1f, b %.1f -> %.1f\n", before_a,
              a.get<HasVelocity>().velocity.x, before_b,
              b.get<HasVelocity>().velocity.x);
  check(a.get<HasVelocity>().velocity.x < before_a &&
            b.get<HasVelocity>().velocity.x > before_b,
        "the plugin resolves it and writes back into HasVelocity");
  check(wall.get<Transform>().position.x == 100,
        "scenery without velocity or mass isn't a collidable");

  // Trigger volumes template on the transform too, and only need a place.
  Entity &zone = ec.createEntity();
  zone.addComponent<trigger_volume::HasTriggerVolume>(
      trigger_volume::AABB{-50, -50, 100, 100, 0, 0});
  ec.merge_entity_arrays();
  SystemManager zones;
  trigger_volume::register_update_systems<Transform>(
      zones, [](const Entity &e, const Transform &t) {
        return trigger_volume::Candidate{e.id, t.position.x, t.position.y, 0.f};
      });
  zones.tick_all(ec.get_entities_for_mod(), 1.f / 60.f);
  check(zone.get<trigger_volume::HasTriggerVolume>().volume.count() == 2,
        "and a trigger volume counts the two inside it");
  EntityHelper::set_default_collection(nullptr);
}

// Kart's shape still works: velocity and collision_config embedded.
struct KartTransform : BaseComponent {
  vec2 position{0.f, 0.f};
  vec2 size{10.f, 10.f};
  vec2 velocity{0.f, 0.f};
  collision::CollisionConfig collision_config{};
};

static void test_embedded_game_type_still_works() {
  EntityCollection ec;
  EntityHelper::set_default_collection(&ec);
  Entity &a = ec.createEntity();
  a.addComponent<KartTransform>().velocity = {50, 0};
  Entity &b = ec.createEntity();
  auto &bt = b.addComponent<KartTransform>();
  bt.position = {8, 0};
  bt.velocity = {-50, 0};
  ec.merge_entity_arrays();
  auto sys =
      std::make_unique<collision::UpdateCollidingEntities<KartTransform>>();
  sys->config.get_collision_scalar = [] { return 100.f; };
  sys->config.get_max_speed = [] { return 500.f; };
  sys->callbacks.normalize_vec = [](const vec2 &v) {
    const float l = std::sqrt(v.x * v.x + v.y * v.y);
    return l < 0.0001f ? vec2{0, 0} : vec2{v.x / l, v.y / l};
  };
  sys->callbacks.dot_product = [](const vec2 &x, const vec2 &y) {
    return x.x * y.x + x.y * y.y;
  };
  sys->callbacks.vector_length = [](const vec2 &v) {
    return std::sqrt(v.x * v.x + v.y * v.y);
  };
  sys->callbacks.get_speed = [](const KartTransform &t) {
    return std::sqrt(t.velocity.x * t.velocity.x + t.velocity.y * t.velocity.y);
  };
  sys->callbacks.check_overlap = [](const KartTransform &x, const KartTransform &y) {
    return x.position.x < y.position.x + y.size.x &&
           x.position.x + x.size.x > y.position.x;
  };
  check(sys->calculate_penetration_depth(a.get<KartTransform>(),
                                         b.get<KartTransform>()) > 0,
        "the direct helpers keep their old signatures");
  SystemManager sm;
  sm.register_update_system(std::move(sys));
  sm.tick_all(ec.get_entities_for_mod(), 1.f / 60.f);
  check(a.get<KartTransform>().velocity.x < 50,
        "a game type that embeds everything still resolves");
  EntityHelper::set_default_collection(nullptr);
}

int main() {
  test_defaults_and_step();
  test_3d();
  test_systems_and_attachment();
  test_collision_uses_the_standard_components();
  test_embedded_game_type_still_works();
  std::printf("transform_velocity_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}
