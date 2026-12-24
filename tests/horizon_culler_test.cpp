#include <afterhours/src/plugins/horizon_culler.h>

#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

using namespace afterhours;
static int run_count = 0, passed = 0;
static void check(bool c, const std::string &what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

// A broad ridge across z=100, a saddle the ray to x=66 passes through, flat elsewhere.
static std::optional<float> terrain(float x, float z) {
  if (std::abs(x) > 400 || z < -50 || z > 600) return std::nullopt;
  const float ridge = 40.f * std::exp(-(z - 100.f) * (z - 100.f) / 800.f);
  const float saddle = 1.f - 0.85f * std::exp(-(x - 28.f) * (x - 28.f) / 300.f);
  return ridge * saddle;
}
static bool box(HorizonCuller &c, float x, float z, float top, float half = 3) {
  return c.is_occluded({x - half, 0, z - half}, {x + half, top, z + half});
}

// Dense ray check: is any sampled point of the box top visible over the
// real terrain? The culler may keep visible boxes; it must not cull one.
static bool really_visible(float x, float z, float top, float half) {
  const Vector3Type cam{0, 8, 0};
  for (float bx = x - half; bx <= x + half; bx += 1.5f)
    for (float bz = z - half; bz <= z + half; bz += 1.5f) {
      bool blocked = false;
      for (float t = 0.04f; t < 0.98f && !blocked; t += 0.01f) {
        const float px = cam.x + (bx - cam.x) * t;
        const float pz = cam.z + (bz - cam.z) * t;
        const float py = cam.y + (top - cam.y) * t;
        if (const auto h = terrain(px, pz); h && *h > py + 0.05f)
          blocked = true;
      }
      if (!blocked) return true;
    }
  return false;
}

int main() {
  HorizonCuller culler;
  check(!culler.is_occluded({-3, 0, 200}, {3, 5, 206}),
        "no horizon, nothing culled");
  culler.build(terrain, {0, 8, 0}, 0.f);
  check(culler.valid(), "built");
  check(box(culler, 0, 220, 6), "a low box behind the ridge is culled");
  check(!box(culler, 0, 220, 90), "a tower over the ridge is kept");
  check(!box(culler, 0, 60, 6), "in front of the ridge is kept");
  check(!box(culler, 66, 220, 10), "through the saddle is kept");
  check(!box(culler, 380, 120, 6), "outside the angular span is kept");
  check(!box(culler, 0, -100, 6), "behind the camera is kept");
  check(!culler.is_occluded({-500, 0, 200}, {500, 5, 210}),
        "a box wider than the horizon is kept");

  // Seeded sweep against dense rays over the same terrain.
  int culled = 0, false_culls = 0, tested = 0;
  unsigned seed = 1337;
  auto next = [&] {
    seed = seed * 1664525u + 1013904223u;
    return float(seed >> 8) / float(1 << 24);
  };
  for (int i = 0; i < 600; ++i) {
    const float x = -160.f + next() * 320.f;
    const float z = 40.f + next() * 360.f;
    const float top = 2.f + next() * 50.f;
    const float half = 2.f + next() * 8.f;
    ++tested;
    if (!box(culler, x, z, top, half)) continue;
    ++culled;
    if (really_visible(x, z, top, half)) ++false_culls;
  }
  check(culled > 20, "the sweep actually culls a useful number");
  check(false_culls == 0, "and never one a dense ray can see");
  std::printf("  sweep: %d/%d culled, %d false\n", culled, tested, false_culls);

  // A hole in the terrain is a hole in the horizon.
  HorizonCuller holed;
  holed.build([](float x, float z) -> std::optional<float> {
    if (x > -35 && x < 35 && z > 55 && z < 155) return std::nullopt;
    return terrain(x, z);
  }, {0, 8, 0}, 0.f);
  check(!box(holed, 0, 220, 6), "unseen terrain does not occlude");

  HorizonCuller under;
  under.build(terrain, {0, -20, 100}, 0.f);
  check(!under.valid(), "a camera under the slope fails open");

  // Structures: a measured wall occludes, a sliver does not.
  HorizonCuller flat;
  flat.build([](float, float) -> std::optional<float> { return 0.f; },
             {0, 8, 0}, 0.f);
  check(!box(flat, 0, 200, 5), "flat ground hides nothing low and near");
  flat.rasterize_occluder({-30, 0, 95}, {30, 35, 105});
  check(flat.occluders_rasterized() == 1, "the wall raised bins");
  check(box(flat, 0, 200, 5), "behind the wall is culled");
  check(!box(flat, 80, 200, 5), "beside the wall is kept");

  std::printf("horizon_culler_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}
