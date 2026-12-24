// Anchoring against callback surfaces, then the level those placements
// make: houses buried to their lowest corner, door steps the library sized,
// a boat on the water and a post on the bed under it.
#include <afterhours/src/graphics.h>
#include <afterhours/src/image.h>
#include <afterhours/src/plugins/world_anchor.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;
namespace wa = afterhours::world_anchor;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static bool near(float a, float b, float eps = 0.01f) {
  return std::fabs(a - b) < eps;
}

// A hillside running down to a lake on the +x side.
static float height(float x, float z) {
  return 1.5f - 0.24f * x + 0.3f * std::sin(z * 0.45f) +
         0.12f * std::sin(x * 0.8f + z);
}

static wa::Surfaces surfaces() {
  wa::Surfaces s;
  s.terrain_height = [](float x, float z) -> std::optional<float> {
    if (std::fabs(x) > 14.f || std::fabs(z) > 12.f)
      return std::nullopt;
    return height(x, z);
  };
  s.water_height = [](float x, float z) -> std::optional<float> {
    return height(x, z) < 0.25f ? std::optional<float>(0.25f) : std::nullopt;
  };
  s.canopy_points = [](Vec3, float) {
    return std::vector<Vec3>{{-6.f, 4.6f, -5.f}, {-2.f, 4.2f, -7.f},
                             {4.5f, 3.2f, -7.f}, {9.f, 3.f, 4.f}};
  };
  return s;
}

int main(int argc, char **argv) {
  const wa::Surfaces world = surfaces();

  check(wa::anchor_from_string("terrain_min_footprint") ==
                wa::Anchor::TerrainMinFootprint &&
            wa::anchor_from_string("water_bed") == wa::Anchor::WaterBed &&
            !wa::anchor_from_string("sky"),
        "level spellings parse and typos don't");
  const auto tree = wa::anchor(world, wa::Anchor::Terrain, {-4, 99, -3});
  check(tree && near(tree->position.y, height(-4, -3)), "terrain sits on it");
  check(!wa::anchor(world, wa::Anchor::Terrain, {99, 0, 0}),
        "outside the level fails instead of guessing");
  check(!wa::anchor(world, wa::Anchor::WaterSurface, {-6, 0, 0}),
        "a boat anchor on dry land fails");

  // The house takes its lowest corner, turned footprint included.
  wa::Options house_options;
  house_options.half_extents = {1.6f, 1.2f};
  house_options.yaw_deg = 30.f;
  const auto house = wa::anchor(world, wa::Anchor::TerrainMinFootprint,
                                {-3, 0, -2}, house_options);
  const auto centre = wa::anchor(world, wa::Anchor::Terrain, {-3, 0, -2});
  check(house && centre && house->position.y < centre->position.y - 0.1f,
        "min footprint is well under the centre on this slope");
  check(house && near(house->yaw_deg, 30.f), "yaw survives");
  wa::Options flat_house = house_options;
  flat_house.yaw_deg = 0.f;
  const auto unturned = wa::anchor(world, wa::Anchor::TerrainMinFootprint,
                                   {-3, 0, -2}, flat_house);
  check(unturned && !near(unturned->position.y, house->position.y, 0.001f),
        "turning the house moves which corners count");

  const auto boat = wa::anchor(world, wa::Anchor::WaterSurface, {9, 0, -2});
  const auto post = wa::anchor(world, wa::Anchor::WaterBed, {9, 0, -2});
  check(boat && near(boat->position.y, 0.25f), "boat floats at the surface");
  check(post && near(post->position.y, height(9, -2)) &&
            post->position.y < boat->position.y,
        "post stands on the bed under it");
  const auto perch = wa::anchor(world, wa::Anchor::NearestCanopy, {-1, 3, -6});
  check(perch && near(perch->position.x, -2.f) && near(perch->position.y, 4.2f),
        "nearest canopy wins");
  check(!wa::anchor(world, wa::Anchor::NearestCanopy, {0, 3, 10},
                    {.canopy_radius = 2.f}),
        "no canopy in reach fails");

  // Snap happens before sampling, offset after, point_at beats yaw.
  const auto snapped = wa::anchor(world, wa::Anchor::Terrain, {-3.4f, 0, -2.6f},
                                  {.snap = 1.f, .offset = {0, 0.5f, 0}});
  check(snapped && near(snapped->position.x, -3.f) &&
            near(snapped->position.y, height(-3, -3) + 0.5f),
        "snap then sample then offset");
  const auto sign = wa::anchor(world, wa::Anchor::Terrain, {0, 0, 0},
                               {.yaw_deg = 45.f, .point_at = Vec3{0, 0, -5}});
  const auto sign_east = wa::anchor(world, wa::Anchor::Terrain, {0, 0, 0},
                                    {.point_at = Vec3{5, 0, 0}});
  check(sign && near(sign->yaw_deg, 0.f), "point_at -z is yaw 0");
  check(sign_east && near(wa::forward_of(sign_east->yaw_deg).x, 1.f) &&
            near(wa::forward_of(sign_east->yaw_deg).z, 0.f),
        "point_at +x really faces +x");
  check(near(rotate(sign_east->rotation, {0, 0, -1}).x, 1.f),
        "and the rotation agrees");

  // Normal alignment: derived from heights here, since no callback is set.
  const auto crate = wa::anchor(world, wa::Anchor::Terrain, {-3, 0, -2},
                                {.normal_strength = 1.f});
  const Vec3 up = rotate(crate->rotation, {0, 1, 0});
  check(crate->normal.x > 0.15f, "slope normal leans downhill");
  check(near(up.x, crate->normal.x, 0.02f) && near(up.y, crate->normal.y, 0.02f),
        "full strength sits flush");
  const auto half = wa::anchor(world, wa::Anchor::Terrain, {-3, 0, -2},
                               {.normal_strength = 0.5f});
  check(rotate(half->rotation, {0, 1, 0}).x < up.x &&
            rotate(half->rotation, {0, 1, 0}).x > 0.05f,
        "half strength leans halfway");
  const auto upright = wa::anchor(world, wa::Anchor::Terrain, {-3, 0, -2});
  check(near(rotate(upright->rotation, {0, 1, 0}).y, 1.f),
        "default placement stays upright");

  // Door steps on flat ground first, where the arithmetic is checkable.
  wa::Surfaces flat;
  flat.terrain_height = [](float, float) { return std::optional<float>(0.f); };
  const auto steps = wa::auto_steps(flat, {{0, 0.72f, 0}, 180.f, 1.1f});
  check(steps && steps->steps.size() == 3 && near(steps->rise, 0.18f, 0.001f),
        "0.72m at 0.18m rises is three treads");
  check(steps && near(steps->steps[0].top, 0.54f) &&
            near(steps->steps[2].top, 0.18f) && steps->steps[0].center.z > 0.f,
        "treads step down away from the door");
  check(steps && steps->rise <= 0.18f + 0.001f &&
            near(steps->steps[0].size.x, 1.1f),
        "rise stays under the maximum, width kept");
  const auto low = wa::auto_steps(flat, {{0, 0.1f, 0}, 180.f, 1.f});
  check(low && low->steps.empty(), "a low sill needs no geometry");
  check(!wa::auto_steps(flat, {{0, -0.5f, 0}, 180.f, 1.f}),
        "a buried sill is level-data error, not steps");
  const auto sloped = wa::auto_steps(world, {{-3, height(-3, -2) + 0.7f, -2},
                                             180.f, 1.1f});
  check(sloped && !sloped->steps.empty() && sloped->rise <= 0.181f &&
            near(sloped->ground.y, height(sloped->ground.x, sloped->ground.z)),
        "sloped ground is resampled where the steps land");
  for (std::size_t i = 1; sloped && i < sloped->steps.size(); i++)
    check(near(sloped->steps[i - 1].top - sloped->steps[i].top, sloped->rise,
               0.001f),
          "rises stay even on a slope");

  // The level itself.
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = 960;
  cfg.height = 540;
  if (!graphics::init(cfg))
    return 1;
  raylib::Camera3D camera{};
  camera.position = {0.f, 4.2f, 11.f};
  camera.target = {1.f, 1.f, -3.f};
  camera.up = {0, 1, 0};
  camera.fovy = 48.f;
  camera.projection = raylib::CAMERA_PERSPECTIVE;
  graphics::begin_frame();
  graphics::clear_background(Color{135, 190, 230, 255});
  raylib::BeginMode3D(camera);
  for (float x = -13.f; x < 13.f; x += 0.65f)
    for (float z = -11.f; z < 8.f; z += 0.65f) {
      const Color grass = height(x, z) < 0.4f ? Color{150, 140, 105, 255}
                                               : Color{96, 140, 84, 255};
      raylib::DrawTriangle3D({x, height(x, z), z},
                             {x, height(x, z + 0.65f), z + 0.65f},
                             {x + 0.65f, height(x + 0.65f, z), z}, grass);
      raylib::DrawTriangle3D({x + 0.65f, height(x + 0.65f, z), z},
                             {x, height(x, z + 0.65f), z + 0.65f},
                             {x + 0.65f, height(x + 0.65f, z + 0.65f),
                              z + 0.65f},
                             grass);
    }
  raylib::DrawPlane({9.f, 0.25f, -1.5f}, {12.f, 20.f}, {70, 130, 180, 255});

  struct House { Vec3 at; Color walls; };
  for (House h : {House{{-6.5f, 0, -5.f}, {205, 180, 145, 255}},
                  House{{-2.5f, 0, -2.5f}, {190, 160, 130, 255}},
                  House{{1.5f, 0, -6.f}, {215, 195, 160, 255}}}) {
    const auto placed = wa::anchor(world, wa::Anchor::TerrainMinFootprint, h.at,
                                   {.half_extents = {1.6f, 1.2f}});
    const float base = placed->position.y;
    raylib::DrawCube({h.at.x, base + 1.35f, h.at.z}, 3.2f, 2.7f, 2.4f, h.walls);
    raylib::DrawCube({h.at.x, base + 2.95f, h.at.z}, 3.7f, 0.5f, 2.9f,
                     {130, 80, 60, 255});
    const float sill = base + 1.25f;
    raylib::DrawCube({h.at.x, sill + 0.65f, h.at.z + 1.22f}, 0.9f, 1.3f, 0.1f,
                     {85, 60, 42, 255});
    const auto door_steps =
        wa::auto_steps(world, {{h.at.x, sill, h.at.z + 1.25f}, 180.f, 1.2f});
    for (const auto &step : door_steps->steps) {
      raylib::DrawCube(step.center, step.size.x, step.size.y, step.size.z,
                       {165, 160, 150, 255});
      raylib::DrawCubeWires(step.center, step.size.x, step.size.y,
                            step.size.z, {90, 88, 80, 255});
    }
  }
  for (Vec3 canopy : world.canopy_points({}, 0.f)) {
    const auto trunk = wa::anchor(world, wa::Anchor::Terrain,
                                  {canopy.x, 0, canopy.z});
    raylib::DrawCylinder({canopy.x, trunk->position.y, canopy.z}, 0.1f, 0.14f,
                         canopy.y - trunk->position.y, 6, {90, 65, 45, 255});
    raylib::DrawSphere({canopy.x, canopy.y + 0.8f, canopy.z}, 0.95f,
                       {55, 105, 70, 255});
  }
  const auto bird = wa::anchor(world, wa::Anchor::NearestCanopy, {4, 3, -6});
  raylib::DrawSphere(bird->position, 0.26f, {210, 90, 70, 255});
  const auto boat_at = wa::anchor(world, wa::Anchor::WaterSurface, {8.5f, 0, -1});
  raylib::DrawCube({boat_at->position.x, boat_at->position.y + 0.2f, -1.f},
                   2.2f, 0.4f, 0.9f, {120, 85, 60, 255});
  raylib::DrawCube({boat_at->position.x, boat_at->position.y + 0.9f, -1.f},
                   0.08f, 1.4f, 0.08f, {90, 65, 45, 255});
  for (float x : {5.5f, 7.f, 8.5f}) { // pier posts stand on the bed
    const auto bed = wa::anchor(world, wa::Anchor::WaterBed, {x, 0, 1.5f});
    if (!bed)
      continue;
    raylib::DrawCube({x, (bed->position.y + 0.8f) / 2, 1.5f}, 0.16f,
                     0.8f - bed->position.y + 0.8f, 0.16f, {100, 75, 55, 255});
  }
  raylib::DrawCube({7.f, 0.85f, 1.5f}, 4.f, 0.12f, 0.8f, {140, 110, 80, 255});
  raylib::EndMode3D();
  raylib::DrawText("world_anchor: houses, door steps, water, canopy perch",
                   24, 20, 20, {30, 40, 55, 255});
  graphics::end_frame();

  const auto capture =
      capture_render_texture_rgba(graphics::get_render_texture());
  check(capture.has_value(), "frame captures");
  if (capture) {
    int water = 0, roofs = 0, steps_px = 0, canopy = 0;
    for (std::size_t p = 0; p + 2 < capture->pixels.size(); p += 4) {
      const int r = capture->pixels[p], g = capture->pixels[p + 1],
                b = capture->pixels[p + 2];
      water += r == 70 && g == 130 && b == 180;
      roofs += r == 130 && g == 80;
      steps_px += r == 165 && g == 160;
      canopy += r == 55 && g == 105;
    }
    check(water > 3000 && roofs > 1000 && canopy > 1000,
          "water, houses and trees drew");
    check(steps_px > 200, "auto steps drew in front of the doors");
  }
  if (argc > 2 && std::string(argv[1]) == "--shot")
    check(capture_render_texture(graphics::get_render_texture(), argv[2]),
          "screenshot writes");
  std::printf("%s: %d/%d checks passed\n", failures ? "FAIL" : "PASS",
              checks - failures, checks);
  return failures ? 1 : 0;
}
