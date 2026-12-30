// 3D package: mesh builders, ray collisions vs the raylib oracle,
// projection round-trips, camera update math, and capture-recorded draws.

#include <cmath>
#include <cstdio>
#include <filesystem>

#include "../src/drawing_helpers.h"
#include "../src/drawing_helpers_3d.h"
#include "../src/graphics.h"
#include "../src/plugins/files.h"
#include "../src/plugins/models.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static bool near(float a, float b, float eps = 0.01f) {
  return std::abs(a - b) < eps;
}

static MatrixType identity() {
  MatrixType m{};
  m.m0 = m.m5 = m.m10 = m.m15 = 1.f;
  return m;
}

static int count_op(const char *op) {
  int n = 0;
  for (const auto &c : capture::calls())
    if (c.op == op)
      n++;
  return n;
}

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("mesh3d_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 200;
  cfg.height = 200;
  cfg.title = "mesh3d test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  // Builders.
  CpuMesh cube = mesh_cube(2, 2, 2);
  check(cube.triangle_count() == 12, "cube has 12 triangles");
  BoundingBoxType cb = mesh_bounds(cube);
  check(near(cb.min.x, -1) && near(cb.max.x, 1), "cube bounds are +-1");
  CpuMesh sphere = mesh_sphere(3, 8, 12);
  check(sphere.triangle_count() == 8 * 12 * 2, "sphere triangle count");
  BoundingBoxType sb = mesh_bounds(sphere);
  check(near(sb.max.y, 3), "sphere reaches radius at pole");
  CpuMesh plane = mesh_plane(10, 10, 2, 2);
  check(plane.triangle_count() == 8, "plane subdivides");
  CpuMesh cyl = mesh_cylinder(1, 2, 4, 8);
  check(cyl.triangle_count() == 8 * 6, "cylinder side+caps triangles");
  CpuMesh cone = mesh_cone(2, 4, 8);
  check(cone.triangle_count() == 8 * 4, "cone has no top cap");
  // Winding must face outward, or backface culling eats the mesh and
  // flat normals point into the solid.
  {
    auto winding_outward = [](const CpuMesh &m, bool use_centroid) {
      bool ok = true;
      for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        Vector3Type a = m.vertices[m.indices[i]];
        Vector3Type b = m.vertices[m.indices[i + 1]];
        Vector3Type c = m.vertices[m.indices[i + 2]];
        Vector3Type n = detail_3d::v3_cross(detail_3d::v3_sub(b, a),
                                             detail_3d::v3_sub(c, a));
        if (detail_3d::v3_len(n) < 1e-6f) continue; // cap fan filler
        Vector3Type ref = use_centroid
            ? Vector3Type{(a.x + b.x + c.x) / 3, (a.y + b.y + c.y) / 3,
                          (a.z + b.z + c.z) / 3}
            : m.normals[m.indices[i]];
        ok = ok && detail_3d::v3_dot(n, ref) > 0.f;
      }
      return ok;
    };
    check(winding_outward(mesh_cylinder(1, 1, 2, 8), true),
          "cylinder triangles wind outward (sides and caps)");
    check(winding_outward(mesh_cone(1, 2, 8), true),
          "cone triangles wind outward");
    check(winding_outward(mesh_torus(2, 0.5f, 8, 8), false),
          "torus winding agrees with its outward normals");
  }
  std::vector<std::uint8_t> gray(9, 128);
  gray[4] = 255;
  CpuMesh hm = mesh_heightmap(gray, 3, 3, Vector3Type{10, 5, 10});
  check(near(mesh_bounds(hm).max.y, 5), "heightmap peak scales to size.y");

  // Ray collisions vs raylib oracle.
  RayType ray{{0, 0, -10}, {0, 0, 1}};
  auto hit_sphere = get_ray_collision_sphere(ray, {0, 0, 0}, 2);
#ifndef AFTER_HOURS_SOKOL
  auto rl_sphere = raylib::GetRayCollisionSphere(
      {{0, 0, -10}, {0, 0, 1}}, {0, 0, 0}, 2);
  check(hit_sphere.hit && near(hit_sphere.distance, rl_sphere.distance),
        "sphere ray matches raylib");
#else
  check(hit_sphere.hit && near(hit_sphere.distance, 8), "sphere ray distance");
#endif
  check(near(hit_sphere.point.z, -2), "sphere hit point on surface");
  check(!get_ray_collision_sphere(ray, {10, 0, 0}, 2).hit, "sphere miss");

  BoundingBoxType box{{-1, -1, -1}, {1, 1, 1}};
  auto hit_box = get_ray_collision_box(ray, box);
#ifndef AFTER_HOURS_SOKOL
  auto rl_box = raylib::GetRayCollisionBox({{0, 0, -10}, {0, 0, 1}}, box);
  check(hit_box.hit && near(hit_box.distance, rl_box.distance),
        "box ray matches raylib");
#else
  check(hit_box.hit && near(hit_box.distance, 9), "box ray distance");
#endif
  check(near(hit_box.normal.z, -1), "box normal faces the ray");

  auto hit_tri = get_ray_collision_triangle(ray, {-1, -1, 0}, {1, -1, 0},
                                            {0, 1, 0});
#ifndef AFTER_HOURS_SOKOL
  auto rl_tri = raylib::GetRayCollisionTriangle({{0, 0, -10}, {0, 0, 1}},
                                                {-1, -1, 0}, {1, -1, 0},
                                                {0, 1, 0});
  check(hit_tri.hit && near(hit_tri.distance, rl_tri.distance),
        "triangle ray matches raylib");
#else
  check(hit_tri.hit && near(hit_tri.distance, 10), "triangle ray distance");
#endif

  auto hit_mesh = get_ray_collision_mesh(ray, cube, identity());
  check(hit_mesh.hit && near(hit_mesh.distance, 9), "mesh ray hits cube face");

  // Projection round-trip: screen -> ray -> point -> screen.
  Camera3D cam{};
  cam.position = {0, 2, -10};
  cam.target = {0, 0, 0};
  cam.up = {0, 1, 0};
  cam.fovy = 60;
  cam.projection = camera::PERSPECTIVE;
  RayType centre = get_screen_to_world_ray_ex({100, 100}, cam, 200, 200);
  Vector2Type back =
      get_world_to_screen_ex(
          detail_3d::v3_add(centre.position,
                            detail_3d::v3_scale(centre.direction, 10.f)),
          cam, 200, 200);
  check(near(back.x, 100, 1.5f) && near(back.y, 100, 1.5f),
        "screen/world round-trip at centre");
  RayType our_ray = get_screen_to_world_ray_ex({150, 60}, cam, 200, 200);
#ifndef AFTER_HOURS_SOKOL
  RayType rl_ray = [&] {
    auto r = raylib::GetScreenToWorldRayEx({150, 60}, cam, 200, 200);
    return RayType{r.position, r.direction};
  }();
  check(near(our_ray.direction.x, rl_ray.direction.x, 0.01f) &&
            near(our_ray.direction.y, rl_ray.direction.y, 0.01f) &&
            near(our_ray.direction.z, rl_ray.direction.z, 0.01f),
        "screen ray direction matches raylib");
#else
  Vector2Type rt = get_world_to_screen_ex(
      detail_3d::v3_add(our_ray.position,
                        detail_3d::v3_scale(our_ray.direction, 10.f)),
      cam, 200, 200);
  check(near(rt.x, 150, 1.5f) && near(rt.y, 60, 1.5f),
        "screen ray round-trips off-centre");
#endif

  // Orbital update preserves distance to target (no input headless).
  Camera3D orb = cam;
  const float dist_before =
      detail_3d::v3_len(detail_3d::v3_sub(orb.position, orb.target));
  update_camera(orb, camera::ORBITAL);
  const float dist_after =
      detail_3d::v3_len(detail_3d::v3_sub(orb.position, orb.target));
  check(near(dist_before, dist_after, 0.1f), "orbital keeps distance");

  // Upload/draw/bounds/unload.
  MeshType mesh = upload_mesh(cube);
  BoundingBoxType mb = get_mesh_bounding_box(mesh);
  check(near(mb.max.x, 1), "uploaded mesh bounds");
  MeshType &unit = unit_cube_mesh();
  check(get_mesh_bounding_box(unit).max.x == 0.5f, "unit cube shared bounds");
#ifndef AFTER_HOURS_SOKOL
  ModelType model = load_model_from_mesh(unit);
  check(model.meshCount == 1, "model from mesh wraps one mesh");
#endif

  capture::enable();
  capture::clear();
  g::begin_drawing();
  {
    ScopedMode3D scope(cam);
    draw_mesh(mesh, identity(), Color{255, 255, 255, 255});
    draw_triangle_3d({-1, -1, 0}, {1, -1, 0}, {0, 1, 0},
                     Color{255, 0, 0, 255});
    draw_grid(10, 1.f);
    draw_bounding_box(box, Color{0, 255, 0, 255});
    draw_circle_3d({0, 0, 0}, 2, {0, 1, 0}, 0, Color{0, 0, 255, 255});
    draw_cube_v({3, 0, 0}, {1, 1, 1}, Color{255, 255, 0, 255});
  }
  g::end_drawing();
  check(count_op("mesh") == 1, "mesh draw records");
  check(count_op("triangle_3d") == 1, "triangle_3d records");
  check(count_op("grid") == 1, "grid records");
  check(count_op("bounding_box") == 1, "bounding box records");
  check(count_op("circle_3d") == 1, "circle_3d records");

  unload_mesh(mesh);
#ifndef AFTER_HOURS_SOKOL
  unload_model(model);
#endif

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}
