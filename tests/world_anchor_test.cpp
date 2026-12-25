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

int main() {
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

  std::printf("%s: %d/%d checks passed\n", failures ? "FAIL" : "PASS",
              checks - failures, checks);
  return failures ? 1 : 0;
}
