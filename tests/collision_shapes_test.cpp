// Circles and spheres beside boxes: exact contacts and impulses, resting
// and tunnelling bounds, the closest-within-radius query, the ECS systems,
// and a rendered scene before and after the solver runs.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <vector>

#include "../src/capture_async.h"
#include "../src/drawing_helpers.h"
#include "../src/drawing_helpers_3d.h"
#include "../src/graphics.h"
#include "../src/plugins/collision_shapes.h"
#include "../src/plugins/files.h"

using namespace afterhours;
namespace cs = afterhours::collision_shapes;
namespace g = afterhours::graphics;

static int checks = 0, failures = 0;
static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}
static bool near(float a, float b, float eps = 1e-5f) {
  return std::abs(a - b) <= eps;
}

static cs::Body2D ball(float x, float y, float r = 0.5f) {
  cs::Body2D b;
  b.shape = cs::Circle{{x, y}, r};
  return b;
}
static cs::Body2D floor_body(float top = 0.f) {
  return cs::static_body(cs::Box2D{{0, top - 0.5f}, {10, 0.5f}});
}

static constexpr int W = 640, H = 440;
static const Color kBg{16, 22, 38, 255};
static const Color kRed{235, 45, 45, 255};

static long count_color(const RGBACapture &c, Color want) {
  long n = 0;
  for (size_t i = 0; i + 3 < c.pixels.size(); i += 4)
    if (std::abs(int(c.pixels[i]) - want.r) <= 16 &&
        std::abs(int(c.pixels[i + 1]) - want.g) <= 16 &&
        std::abs(int(c.pixels[i + 2]) - want.b) <= 16)
      n++;
  return n;
}
static void centroid(const RGBACapture &c, Color want, double &x, double &y) {
  double sx = 0, sy = 0;
  long n = 0;
  for (int py = 0; py < c.height; py++)
    for (int px = 0; px < c.width; px++) {
      const size_t i = (size_t(py) * c.width + px) * 4;
      if (std::abs(int(c.pixels[i]) - want.r) <= 16 &&
          std::abs(int(c.pixels[i + 1]) - want.g) <= 16 &&
          std::abs(int(c.pixels[i + 2]) - want.b) <= 16) {
        sx += px;
        sy += py;
        n++;
      }
    }
  x = n ? sx / n : -1;
  y = n ? sy / n : -1;
}

int main() {
  // --- contacts, exactly ---
  {
    auto hit = cs::contact(cs::Circle{{0, 0}, 1}, cs::Circle{{1.5f, 0}, 1});
    check(hit && near(hit->penetration, 0.5f) && near(hit->normal.x, 1) &&
              near(hit->point.x, 0.75f),
          "circle-circle penetration, normal and point");
    check(!cs::contact(cs::Circle{{0, 0}, 1}, cs::Circle{{2, 0}, 1}),
          "touching circles aren't penetrating");
    auto corner = cs::contact(cs::Circle{{1.3f, 1.4f}, 0.6f},
                              cs::Box2D{{0, 0}, {1, 1}});
    check(corner && near(corner->penetration, 0.1f, 1e-5f) &&
              near(corner->normal.x, -0.6f) && near(corner->normal.y, -0.8f),
          "a circle at a box corner gets the corner normal");
    auto inside =
        cs::contact(cs::Circle{{0.8f, 0}, 0.5f}, cs::Box2D{{0, 0}, {1, 1}});
    check(inside && near(inside->penetration, 0.7f) &&
              near(inside->normal.x, -1),
          "a centre inside the box exits by the nearest face");
    auto flipped =
        cs::contact(cs::Box2D{{0, 0}, {1, 1}}, cs::Circle{{0.8f, 0}, 0.5f});
    check(flipped && near(flipped->normal.x, 1) &&
              near(flipped->penetration, 0.7f),
          "swapping the shapes flips the normal and nothing else");
    auto boxes = cs::contact(cs::Box2D{{0, 0}, {1, 2}},
                             cs::Box2D{{1.6f, 0.5f}, {1, 2}});
    check(boxes && near(boxes->penetration, 0.4f) && near(boxes->normal.x, 1),
          "boxes separate along their least overlap");
    auto same = cs::contact(cs::Circle{{0, 0}, 1}, cs::Circle{{0, 0}, 1});
    check(same && near(same->penetration, 2) && near(same->normal.x, 1),
          "coincident centres get a stable direction, not a NaN");
    check(!cs::contact(cs::Circle{{0, 0}, 0}, cs::Circle{{0, 0}, 1}) &&
              !cs::contact(cs::Shape3D{cs::Sphere{{0, 0, 0}, -1}},
                           cs::Shape3D{cs::Sphere{{0, 0, 0}, 1}}),
          "degenerate shapes have no contacts");
    auto spheres = cs::contact(cs::Sphere{{0, 0, 0}, 1},
                               cs::Sphere{{0, 1.2f, 0.9f}, 1});
    check(spheres && near(spheres->penetration, 0.5f, 1e-5f) &&
              near(spheres->normal.y, 0.8f) && near(spheres->normal.z, 0.6f),
          "sphere-sphere in three dimensions");
    auto crate = cs::contact(cs::Sphere{{0, 1.3f, 0}, 0.5f},
                             cs::Box3D{{0, 0, 0}, {1, 1, 1}});
    check(crate && near(crate->penetration, 0.2f) && near(crate->normal.y, -1),
          "a sphere resting into a crate's top face");
  }

  // --- impulses: no dt anywhere, restitution is the number it says ---
  {
    cs::Body2D a = ball(0, 0, 1), b = ball(1.8f, 0, 1);
    a.velocity = {4, 0};
    a.restitution = b.restitution = 1.f;
    check(cs::resolve(a, b), "the pair resolves");
    std::printf("  elastic equal masses: a %.4f b %.4f, centres %.3f %.3f\n",
                a.velocity.x, b.velocity.x, a.center().x, b.center().x);
    check(near(a.velocity.x, 0) && near(b.velocity.x, 4),
          "equal masses swap velocity in an elastic hit");
    check(near(b.center().x - a.center().x, 2.f),
          "the correction leaves them exactly touching");

    cs::Body2D heavy = ball(0, 0, 1), light = ball(1.9f, 0, 1);
    heavy.inverse_mass = 0.25f; // four times the mass
    heavy.velocity = {4, 0};
    heavy.restitution = light.restitution = 0.f;
    cs::resolve(heavy, light);
    check(near(heavy.velocity.x * 4 + light.velocity.x, 16.f, 1e-4f),
          "momentum survives an uneven hit");
    check(near(heavy.velocity.x, light.velocity.x, 1e-5f),
          "restitution 0 sends them on together");

    for (float speed : {2.f, 100.f}) {
      cs::Body2D dropped = ball(0, 0.45f);
      cs::Body2D f = floor_body();
      dropped.velocity = {0, -speed};
      dropped.restitution = 0.5f;
      cs::resolve(dropped, f);
      std::printf("  bounce from %.0f: %.4f\n", speed, dropped.velocity.y);
      check(near(dropped.velocity.y, speed / 2, 1e-4f),
            "restitution doesn't shrink at high speed");
      check(near(dropped.center().y, 0.5f), "the ball ends on the floor");
      check(f.center().y == -0.5f, "a static floor doesn't move");
    }

    cs::Body2D away = ball(0, 0.45f);
    cs::Body2D f = floor_body();
    away.velocity = {0, 3};
    cs::resolve(away, f);
    check(away.velocity.y == 3.f && near(away.center().y, 0.5f),
          "a separating body is corrected, not pulled back");

    cs::Body2D s1 = cs::static_body(cs::Circle{{0, 0}, 1});
    cs::Body2D s2 = cs::static_body(cs::Circle{{1, 0}, 1});
    check(!cs::resolve(s1, s2), "two static bodies need no solver");

    cs::Body2D sliding = ball(0, 0.45f);
    cs::Body2D rough = floor_body();
    sliding.velocity = {6, -4};
    sliding.restitution = 0;
    sliding.friction = rough.friction = 0.5f;
    cs::resolve(sliding, rough);
    std::printf("  friction: sliding x 6 -> %.4f\n", sliding.velocity.x);
    check(near(sliding.velocity.x, 4.f, 1e-4f),
          "friction takes mu times the normal impulse, no more");
  }

  // --- steps: resting, frame rate, tunnelling ---
  {
    std::vector<cs::Body2D> scene{ball(0, 0.5f), floor_body()};
    scene[0].restitution = 0;
    for (int i = 0; i < 600; i++)
      cs::step(scene, 1.f / 60, {0, -9.8f});
    std::printf("  resting after 10s: y %.6f vy %.6f\n", scene[0].center().y,
                scene[0].velocity.y);
    check(near(scene[0].center().y, 0.5f, 1e-6f) &&
              near(scene[0].velocity.y, 0.f, 1e-6f),
          "a resting ball stays exactly where it rests");

    // The impulse itself can't see dt, so the same impact at three frame
    // rates gives the same rebound. Integration still differs by dt, which
    // is what the convergence check below measures instead of hiding.
    float rebounds[3] = {};
    const float rates[3] = {1.f / 30, 1.f / 60, 1.f / 120};
    for (int i = 0; i < 3; i++) {
      std::vector<cs::Body2D> s{ball(0, 0.52f), floor_body()};
      s[0].velocity = {0, -10};
      cs::step(s, rates[i], {0, 0});
      rebounds[i] = s[0].velocity.y;
    }
    std::printf("  rebound at 30/60/120Hz: %.5f %.5f %.5f\n", rebounds[0],
                rebounds[1], rebounds[2]);
    check(near(rebounds[0], 5) && near(rebounds[1], 5) &&
              near(rebounds[2], 5),
          "the rebound is identical at every frame rate");

    float heights[3] = {};
    for (int i = 0; i < 3; i++) {
      std::vector<cs::Body2D> s{ball(0, 6), floor_body()};
      s[0].restitution = 0.5f;
      for (float t = 0; t < 1.0f - 1e-6f; t += rates[i])
        cs::step(s, rates[i], {0, -9.8f});
      heights[i] = s[0].center().y;
    }
    std::printf("  height after 1s at 30/60/120Hz: %.4f %.4f %.4f\n",
                heights[0], heights[1], heights[2]);
    check(std::abs(heights[1] - heights[2]) <
              std::abs(heights[0] - heights[1]),
          "finer steps converge rather than drifting");

    const auto shot = [](int max_substeps) {
      std::vector<cs::Body2D> s{
          ball(-1.5f, 0, 0.25f),
          cs::static_body(cs::Box2D{{0, 0}, {0.1f, 3}})};
      s[0].velocity = {90, 0};
      cs::SolveOptions options;
      options.max_substeps = max_substeps;
      cs::step(s, 1.f / 30, {0, 0}, options);
      return s[0];
    };
    const cs::Body2D stopped = shot(64);
    const cs::Body2D through = shot(1);
    std::printf("  tunnelling: substepped x %.3f vx %.1f; one substep x %.3f "
                "vx %.1f\n",
                stopped.center().x, stopped.velocity.x, through.center().x,
                through.velocity.x);
    check(stopped.center().x < 0 && near(stopped.velocity.x, -45.f),
          "a ball at 90 units a second bounces off a thin wall");
    check(through.center().x > 0 && through.velocity.x == 90.f,
          "past the substep cap it tunnels, which is the stated bound");
  }

  // --- closest within a radius, subject to a cap ---
  {
    const std::vector<Vector2Type> points{{3, 0}, {1, 0}, {-1, 0},
                                          {0, 2}, {9, 9}, {0.5f, 0}};
    const auto found = cs::closest_within_radius(
        std::span<const Vector2Type>(points), {0, 0}, 3.f, 3);
    check(found == std::vector<size_t>({5, 1, 2}),
          "nearest first, capped, ties by index");
    check(cs::closest_within_radius(std::span<const Vector2Type>(points),
                                    {0, 0}, 3.f, 99)
                  .size() == 5,
          "the radius is inclusive and the far point stays out");
    check(cs::closest_within_radius(std::span<const Vector2Type>(points),
                                    {0, 0}, 3.f, 0)
              .empty(),
          "a cap of zero asks for nothing");
    std::vector<cs::Body3D> bodies(3);
    bodies[0].shape = cs::Sphere{{0, 0, 4}, 0.5f};
    bodies[1].shape = cs::Sphere{{0, 1, 0}, 0.5f};
    bodies[2].shape = cs::Box3D{{2, 0, 0}, {1, 1, 1}};
    check(cs::closest_within_radius(std::span<const cs::Body3D>(bodies),
                                    {0, 0, 0}, 5.f, 2) ==
              std::vector<size_t>({1, 2}),
          "bodies query by centre in 3D too");
  }

  // --- ECS ---
  {
    SystemManager systems;
    auto sys = std::make_unique<cs::StepBodies2D>();
    systems.register_update_system(std::move(sys));
    Entity &e_ball = EntityHelper::createEntity();
    Entity &e_floor = EntityHelper::createEntity();
    cs::Body2D dropped = ball(0, 2);
    dropped.restitution = 0;
    e_ball.addComponent<cs::HasBody2D>(dropped);
    e_floor.addComponent<cs::HasBody2D>(floor_body());
    EntityHelper::get_default_collection().merge_entity_arrays();
    for (int i = 0; i < 120; i++)
      systems.tick_all(EntityHelper::get_entities_for_mod(), 1.f / 60);
    check(near(e_ball.get<cs::HasBody2D>().body.center().y, 0.5f, 1e-4f),
          "the system drops an entity's body onto the floor");
  }

  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("collision_shapes_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "collision shapes test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed (%d maths checks ran)\n", checks);
    return failures ? 1 : 0;
  }

  // Spheres over crates and a floor, then the solver for a second and a
  // half. The numbers below come from the bodies, not the picture.
  std::vector<cs::Body3D> bodies;
  bodies.push_back(cs::static_body(cs::Box3D{{0, -0.5f, 0}, {6, 0.5f, 3}}));
  bodies.push_back(
      cs::static_body(cs::Box3D{{-2.4f, 0.8f, 0}, {0.8f, 0.8f, 0.8f}}));
  bodies.push_back(
      cs::static_body(cs::Box3D{{2.6f, 0.5f, -0.4f}, {0.7f, 0.5f, 0.7f}}));
  const Vector3Type starts[4] = {
      {-2.2f, 3.4f, 0}, {-0.4f, 4.2f, 0.4f}, {0.7f, 3.2f, -0.2f}, {2.5f, 3.8f, -0.4f}};
  const float radii[4] = {0.55f, 0.65f, 0.5f, 0.6f};
  for (int i = 0; i < 4; i++) {
    cs::Body3D b;
    b.shape = cs::Sphere{starts[i], radii[i]};
    b.restitution = 0.35f;
    b.friction = 0.4f;
    bodies.push_back(b);
  }
  const Color colors[7] = {Color{38, 84, 72, 255}, Color{180, 120, 60, 255},
                           Color{150, 96, 52, 255}, kRed,
                           Color{45, 110, 235, 255}, Color{245, 205, 45, 255},
                           Color{60, 200, 110, 255}};
  const auto scene = [&] {
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    g::clear_background(kBg);
    Camera3D cam{};
    cam.position = {6.5f, 5.5f, 10.5f};
    cam.target = {0, 1.2f, 0};
    cam.up = {0, 1, 0};
    cam.fovy = 42;
    cam.projection = camera::PERSPECTIVE;
    begin_3d(cam);
    for (size_t i = 0; i < bodies.size(); i++) {
      if (auto *s = std::get_if<cs::Sphere>(&bodies[i].shape))
        draw_sphere(s->center, s->radius, colors[i]);
      else {
        const auto &b = std::get<cs::Box3D>(bodies[i].shape);
        draw_cube(b.center, b.half_extents.x * 2, b.half_extents.y * 2,
                  b.half_extents.z * 2, colors[i]);
        draw_cube_wires(b.center, b.half_extents.x * 2,
                        b.half_extents.y * 2, b.half_extents.z * 2,
                        Color{225, 232, 245, 255});
      }
    }
    end_3d();
    end_texture_mode();
    auto shot = capture_render_texture_rgba(rt);
    unload_render_texture(rt);
    return shot ? *shot : RGBACapture{};
  };
  const auto write_shot = [](const RGBACapture &c, const char *name) {
    const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
    if (!dir)
      return;
    std::filesystem::create_directories(dir);
    capture_async::save_png(c, std::filesystem::path(dir) / name);
  };

  auto before = scene();
  for (int i = 0; i < 90; i++)
    cs::step(bodies, 1.f / 60, {0, -9.8f, 0});
  auto after = scene();
  float worst = 0;
  for (size_t i = 0; i < bodies.size(); i++)
    for (size_t j = i + 1; j < bodies.size(); j++)
      if (auto hit = cs::contact(bodies[i].shape, bodies[j].shape))
        worst = std::max(worst, hit->penetration);
  double bx = 0, by = 0, ax = 0, ay = 0;
  centroid(before, kRed, bx, by);
  centroid(after, kRed, ax, ay);
  std::printf("  scene: red before %ld px at %.0f,%.0f; after %ld px at "
              "%.0f,%.0f; worst penetration %.5f; ball y %.3f\n",
              count_color(before, kRed), bx, by, count_color(after, kRed), ax,
              ay, worst, bodies[3].center().y);
  check(count_color(before, kRed) > 800 && count_color(after, kRed) > 800,
        "the spheres render in both frames");
  check(ay > by + 50, "gravity and contacts bring the ball down the frame");
  check(worst < 0.02f, "nothing is left meaningfully inside anything else");
  check(bodies[3].center().y > 1.5f,
        "the red ball lands on its crate rather than through it");
  write_shot(before, "before.png");
  write_shot(after, "after.png");

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}
