// A footstep cast over grass, a road, a bridge deck, a rock, and a mesh
// ramp. The screenshot colours every terrain cell by casting a real ray
// at it and reading hit.material, so what's on screen is what the API
// answered.
//
//   surface_material_test --shot out.png
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/drawing_helpers_3d.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/models.h>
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

int main(int argc, char **argv) {
  const char *shot = argc > 2 && std::strcmp(argv[1], "--shot") == 0 ? argv[2] : nullptr;

  HeightfieldSurface terrain;
  terrain.height = terrain_height;
  terrain.bounds = {{-12, 0, -12}, {12, 0, 12}};
  terrain.default_material = GRASS;
  terrain.step = 0.25f;
  // One-unit cells: a road along X at z in [-1,1), sand in the far corner.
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
          ramp, model_transform({7.f, 1.2f, 6.f}, 0.f, {1, 1, 1}), WOOD),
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

  // A sloped ray into a hill finds the surface, not a march step.
  const RayType sloped{{-11.f, 2.2f, -6.f},
                       vector3_normalize({1.f, -0.25f, 0.f})};
  const SurfaceHit hill = terrain.raycast(sloped);
  check(hill && near(hill.collision.point.y,
                     terrain_height(hill.collision.point.x, -6.f), 0.01f),
        "bisection lands on the slope");
  check(hill.material == GRASS, "the slope knows its material");

  // Callback map where the grid has no cell, default where neither does.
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

  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = 960;
  cfg.height = 540;
  if (!graphics::init(cfg)) return 1;

  raylib::RenderTexture2D rt = raylib::LoadRenderTexture(960, 540);
  raylib::BeginTextureMode(rt);
  raylib::ClearBackground(Color{150, 195, 225, 255});
  Camera3D cam{{13.f, 13.f, 17.f}, {0, 0, 0}, {0, 1, 0}, 42.f,
               camera::PERSPECTIVE};
  raylib::BeginMode3D(cam);
  const auto colour = [](MaterialID m) {
    switch (m) {
    case ROAD: return Color{105, 100, 95, 255};
    case SAND: return Color{225, 200, 140, 255};
    case WOOD: return Color{150, 105, 65, 255};
    case STONE: return Color{130, 135, 145, 255};
    default: return Color{96, 168, 80, 255};
    }
  };
  int road_cells = 0;
  for (int cx = 0; cx < 24; cx++)
    for (int cz = 0; cz < 24; cz++) {
      const float x0 = -12.f + cx, z0 = -12.f + cz;
      const SurfaceHit hit = terrain.raycast({{x0 + 0.5f, 10.f, z0 + 0.5f},
                                              {0, -1, 0}});
      road_cells += hit.material == ROAD;
      const auto p = [](float x, float z) {
        return Vector3Type{x, terrain_height(x, z), z};
      };
      draw_triangle_3d(p(x0, z0 + 1), p(x0 + 1, z0 + 1), p(x0 + 1, z0),
                       colour(hit.material));
      draw_triangle_3d(p(x0, z0 + 1), p(x0 + 1, z0), p(x0, z0),
                       colour(hit.material));
    }
  check(road_cells == 48, "every road cell answered ROAD");
  draw_cube({0, 1.8f, 0}, 4.f, 0.4f, 2.4f, colour(WOOD));
  draw_cube({-1.7f, 0.7f, 0}, 0.3f, 1.8f, 0.3f, colour(WOOD));
  draw_cube({1.7f, 0.7f, 0}, 0.3f, 1.8f, 0.3f, colour(WOOD));
  draw_sphere({-7.f, 0.6f, 6.f}, 1.4f, colour(STONE));
  draw_cube({7.f, 1.2f, 6.f}, 3.f, 0.3f, 2.f, colour(WOOD));

  // The casts this test asserted, drawn where they landed.
  for (Vector3Type at : {Vector3Type{-8, 0, -6}, Vector3Type{7, 0, 0},
                         Vector3Type{0, 0, 0}, Vector3Type{-7, 0, 6},
                         Vector3Type{7, 0, 6}, Vector3Type{9, 0, 9}}) {
    const SurfaceHit hit = down(at.x, at.z);
    if (!hit) continue;
    draw_line_3d({at.x, 7.f, at.z}, hit.collision.point, Color{230, 60, 60, 255});
    draw_sphere(hit.collision.point, 0.22f, Color{230, 60, 60, 255});
  }
  raylib::EndMode3D();
  raylib::DrawText("Ray hits by material: grass, road, bridge wood, stone, sand",
                   24, 18, 24, Color{25, 40, 55, 255});
  raylib::EndTextureMode();
  if (shot) {
    auto frame = capture_render_texture_rgba(rt);
    check(frame.has_value(), "frame captures");
    if (frame) {
      raylib::Image img{const_cast<uint8_t *>(frame->pixels.data()), 960, 540, 1,
                        raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
      check(raylib::ExportImage(img, shot), "shot writes");
    }
  }
  printf("surface_material: %d/%d checks passed\n", passed, run);
  graphics::shutdown();
  return passed == run ? 0 : 1;
}
