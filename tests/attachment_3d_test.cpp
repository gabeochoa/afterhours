#define FMT_HEADER_ONLY
#include <fmt/format.h>
#include <afterhours/src/drawing_helpers_3d.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/attachment.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace afterhours;
static int run = 0, passed = 0;
static void check(bool c, const char *e, int l) {
  run++;
  if (c) passed++; else fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check((e), #e, __LINE__)
static bool near(float a, float b) { return std::fabs(a - b) < 0.001f; }
static Quat yaw(float deg) {
  return quaternion_from_axis_angle({0, 1, 0}, deg * DEG2RAD);
}
struct Drink : BaseComponent {};
struct Crate : BaseComponent {};

int main() {
  EntityCollection ec;
  Entity &player = ec.createEntity();
  Entity &drink = ec.createEntity();
  Entity &second = ec.createEntity();
  Entity &crate = ec.createEntity();
  Entity &rope_a = ec.createEntity();
  Entity &rope_b = ec.createEntity();
  ec.merge_entity_arrays();
  player.addComponent<HasPose3D>(Pose3D{{0, 0, 0}, yaw(90.f), {1, 1, 1}});
  player.addComponent<HasVelocity3D>();
  player.get<HasVelocity3D>().linear = {1, 0, 0};
  player.get<HasVelocity3D>().angular = {0, 2, 0};
  auto &sockets = player.addComponent<HasSockets>();
  sockets.sockets["hand"] = Pose3D{{1, 1.1f, 0}, {0, 0, 0, 1}, {1, 1, 1}};
  sockets.sockets["back"] = Pose3D{{-0.4f, 1.2f, 0}, {0, 0, 0, 1}, {1, 1, 1}};
  drink.addComponent<Drink>();
  crate.addComponent<Crate>();

  CHECK(attachment::attach_to_socket(ec, drink, player, "hand"));
  const auto held = attachment::world_pose_3d(ec, drink);
  CHECK(held && near(held->position.x, 0) && near(held->position.y, 1.1f) &&
        near(held->position.z, -1)); // +X in hand space is -Z at yaw 90
  CHECK(!attachment::attach_to_socket(ec, second, player, "hand"));
  CHECK(!attachment::attach_to_socket(ec, second, player, "elbow"));
  CHECK(attachment::held_by<Drink>(ec, player.id) == drink.id);
  CHECK(attachment::held_in_socket(ec, player.id, "hand") == drink.id);
  // A filter is the game's rule: crates do not go on backs here.
  CHECK(!attachment::attach_to_socket(
      ec, crate, player, "back",
      [](const Entity &c, const Entity &) { return !c.has<Crate>(); }));

  // Rigid velocity: arm's length swing is omega x r.
  const auto v = attachment::world_velocity(ec, drink);
  printf("  drink velocity %.2f %.2f %.2f\n", v.linear.x, v.linear.y,
         v.linear.z);
  CHECK(near(v.linear.x, -1) && near(v.linear.z, 0));
  CHECK(near(v.angular.y, 2));

  // A rope is nesting, and a cycle is refused in 3D too.
  crate.addComponent<HasPose3D>(Pose3D{{2.6f, 0.4f, 0.6f}, yaw(-20.f), {1, 1, 1}});
  CHECK(attachment::attach_3d(ec, rope_a, crate,
                              Pose3D{{-0.7f, 0.2f, 0}, {0, 0, 0, 1}, {1, 1, 1}}));
  CHECK(attachment::attach_3d(ec, rope_b, rope_a,
                              Pose3D{{-0.7f, 0.1f, 0}, {0, 0, 0, 1}, {1, 1, 1}}));
  CHECK(attachment::world_pose_3d(ec, rope_b).has_value());
  CHECK(!attachment::attach_3d(ec, crate, rope_b));

  // Scale composes, and dropping keeps pose and motion.
  player.get<HasPose3D>().pose.scale = {2, 1, 1};
  const auto scaled = attachment::world_pose_3d(ec, drink);
  CHECK(scaled && near(scaled->position.z, -2) && near(scaled->scale.x, 2));
  player.get<HasPose3D>().pose.scale = {1, 1, 1};

  // Screenshot scene: the player turned, drink in hand, crate and rope.
  player.get<HasPose3D>().pose = Pose3D{{-1.2f, 0, 0.4f}, yaw(35.f), {1, 1, 1}};
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 500;
  if (!graphics::init(config)) return 1;
  Camera3D cam{};
  cam.position = {4.5f, 4.2f, 6.5f};
  cam.target = {0.4f, 0.8f, 0};
  cam.up = {0, 1, 0};
  cam.fovy = 42.f;
  cam.projection = camera::PERSPECTIVE;
  graphics::begin_frame();
  graphics::clear_background(Color{26, 32, 46, 255});
  begin_3d(cam);
  draw_grid(12, 1.f);
  draw_cube_v({-1.2f, 0.75f, 0.4f}, {0.55f, 1.5f, 0.35f}, Color{70, 130, 220, 255});
  draw_sphere({-1.2f, 1.75f, 0.4f}, 0.24f, Color{240, 205, 170, 255});
  const auto drink_pose = attachment::world_pose_3d(ec, drink);
  draw_cube_v(drink_pose->position, {0.22f, 0.42f, 0.22f}, Color{230, 80, 70, 255});
  draw_line_3d({-1.2f, 1.15f, 0.4f}, drink_pose->position, Color{240, 205, 170, 255});
  const auto crate_pose = attachment::world_pose_3d(ec, crate);
  draw_cube_v(crate_pose->position, {0.9f, 0.8f, 0.9f}, Color{180, 130, 80, 255});
  draw_cube_wires_v(crate_pose->position, {0.92f, 0.82f, 0.92f}, Color{90, 65, 40, 255});
  Vec3 previous = crate_pose->position;
  for (Entity *segment : {&rope_a, &rope_b}) {
    const auto pose = attachment::world_pose_3d(ec, *segment);
    draw_line_3d(previous, pose->position, Color{230, 220, 190, 255});
    draw_sphere(pose->position, 0.09f, Color{230, 220, 190, 255});
    previous = pose->position;
  }
  end_3d();
  graphics::end_frame();
  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(shot.has_value());
  if (shot) {
    int ink = 0;
    for (size_t i = 0; i + 3 < shot->pixels.size(); i += 4)
      if (shot->pixels[i] > 80 || shot->pixels[i + 2] > 110) ink++;
    printf("  scene ink pixels: %d\n", ink);
    CHECK(ink > 3000);
    if (const char *path = std::getenv("AH_GAPS2_SHOT")) {
      raylib::Image img{const_cast<unsigned char *>(shot->pixels.data()),
                        shot->width, shot->height, 1,
                        raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
      CHECK(raylib::ExportImage(img, path));
    }
  }
  graphics::shutdown();

  const auto before_drop = attachment::world_pose_3d(ec, drink);
  const auto velocity = attachment::world_velocity(ec, drink);
  CHECK(attachment::detach_inheriting(ec, drink));
  CHECK(!attachment::is_attached(drink));
  CHECK(near(drink.get<HasPose3D>().pose.position.x, before_drop->position.x));
  CHECK(near(drink.get<HasVelocity3D>().linear.x, velocity.linear.x));
  CHECK(!attachment::held_by<Drink>(ec, player.id).has_value());

  // Cleanup still detaches the chain's head.
  crate.cleanup = true;
  CHECK(attachment::prune(ec) >= 1);
  CHECK(!attachment::is_attached(rope_a));

  printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
