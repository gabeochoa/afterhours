#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <afterhours/src/plugins/surface_material.h>

using namespace afterhours;

static int run = 0, passed = 0;
static void check(bool c, const std::string &what) {
  run++;
  if (c) passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static bool near(float a, float b, float eps = 0.02f) {
  return std::abs(a - b) < eps;
}

enum : MaterialID { GRASS = 1, ROAD = 2, WOOD = 3, STONE = 4, SAND = 5 };

static float terrain_height(float x, float z) {
  return 0.7f * std::sin(x * 0.35f) + 0.5f * std::cos(z * 0.45f) - 0.2f;
}

int main() {
  HeightfieldSurface terrain;
  terrain.height = terrain_height;
  terrain.bounds = {{-12, 0, -12}, {12, 0, 12}};
  terrain.default_material = GRASS;
  terrain.step = 0.25f;
  terrain.materials = IndexedGrid<MaterialID>(-12.f, -12.f, 1.f, 24, 24);
  for (int x = 0; x < 24; x++)
    for (int z = 0; z < 24; z++) {
      const float wz = -12.f + static_cast<float>(z);
      if (wz >= -1.f && wz < 1.f) terrain.materials.set(x, z, ROAD);
      else if (x >= 18 && z >= 18) terrain.materials.set(x, z, SAND);
    }

  CpuMesh ramp = mesh_cube(3.f, 0.3f, 2.f);
  const std::vector<CollisionShape> shapes = {
      CollisionShape::make_box({{-2, 1.6f, -1.2f}, {2, 2.f, 1.2f}}, WOOD),
      CollisionShape::make_sphere({-7.f, 0.6f, 6.f}, 1.4f, STONE),
      CollisionShape::make_mesh(
          ramp, matrix_translate(7.f, 1.2f, 6.f), WOOD),
      CollisionShape::make_box({{30, 30, 30}, {31, 31, 31}}, NO_MATERIAL)};
  const auto down = [&](float x, float z, float from = 10.f) {
    return raycast_surface({{x, from, z}, {0, -1, 0}}, shapes, &terrain);
  };

  const SurfaceHit grass = down(-8.f, -6.f);
  check(grass && grass.material == GRASS && grass.from_heightfield, "grass underfoot");
  check(near(grass.collision.point.y, terrain_height(-8.f, -6.f)),
        "the hit sits on the heightfield");
  check(grass.collision.normal.y > 0.7f, "terrain normal points up");
  check(down(7.f, 0.f).material == ROAD, "the road strip reads as road");
  check(down(7.f, 0.99f).material == ROAD && down(7.f, 1.01f).material == GRASS,
        "the grid edge is half-open, as IndexedGrid promises");
  check(down(9.f, 9.f).material == SAND, "sand corner");

  const SurfaceHit bridge = down(0.f, 0.f);
  check(bridge.material == WOOD && !bridge.from_heightfield &&
            bridge.shape_index == 0,
        "the bridge deck wins over the road beneath it");
  check(near(bridge.collision.point.y, 2.f), "bridge hit is the deck top");
  check(down(-7.f, 6.f).material == STONE, "sphere rock");
  check(down(7.f, 6.f).material == WOOD, "mesh ramp carries its material");
  check(down(0.f, 0.f, 1.5f).material == ROAD,
        "a cast starting under the deck finds the road");

  check(!raycast_surface({{0, 10, 0}, {0, 1, 0}}, shapes, &terrain),
        "an upward ray inside the field ends, and hits nothing");
  check(!terrain.raycast({{-20.f, 10.f, 0.f}, {1.f, 0.f, 0.f}}),
        "a level ray above every hill crosses the field and ends");
  check(terrain.raycast({{-20.f, 0.f, -6.f}, {1.f, 0.f, 0.f}}).collision.hit,
        "a level ray from outside finds a hill");
  check(!down(40.f, 40.f), "outside the field and shapes, nothing");
  check(!raycast_surface({{0, -5, -6}, {0, -1, 0}}, {}, &terrain),
        "a ray starting underground doesn't report a hill's underside");
  check(!raycast_surface({{0, 10, 0}, {0, -1, 0}}, shapes, &terrain, 3.f),
        "max_distance is honoured");

  const RayType sloped{{-11.f, 2.2f, -6.f},
                       vector3_normalize({1.f, -0.25f, 0.f})};
  const SurfaceHit hill = terrain.raycast(sloped);
  check(hill && near(hill.collision.point.y,
                     terrain_height(hill.collision.point.x, -6.f), 0.01f),
        "bisection lands on the slope");
  check(hill.material == GRASS, "the slope knows its material");

  HeightfieldSurface callback_only;
  callback_only.height = [](float, float) { return 0.f; };
  callback_only.material_at = [](float x, float) {
    return x > 0.f ? SAND : NO_MATERIAL;
  };
  callback_only.default_material = GRASS;
  check(callback_only.material(5.f, 0.f) == SAND, "material callback answers");
  check(callback_only.material(-5.f, 0.f) == GRASS, "and the default fills its silence");
  check(terrain.material(-8.f, -6.f) == GRASS, "default fills empty grid cells");
  const SurfaceHit untagged =
      raycast_surface({{30.5f, 40.f, 30.5f}, {0, -1, 0}}, shapes, &terrain);
  check(untagged && untagged.material == NO_MATERIAL,
        "an untagged shape says so instead of becoming grass");

  int road_cells = 0;
  for (int cx = 0; cx < 24; cx++)
    for (int cz = 0; cz < 24; cz++)
      road_cells += terrain.raycast({{cx - 11.5f, 10.f, cz - 11.5f},
                                     {0, -1, 0}}).material == ROAD;
  check(road_cells == 48, "every road cell answered ROAD");
  printf("surface_material: %d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
