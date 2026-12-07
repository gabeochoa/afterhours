
#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/terrain_steering.h>

#include <cmath>
#include <cstdio>
#include <string>

using namespace afterhours;
using namespace afterhours::terrain_steering;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

static bool near(float a, float b, float tol = 1e-4f) {
  return std::fabs(a - b) <= tol;
}

int main() {
  HeightSampler flat = [](float, float) { return 0.f; };
  HeightSampler slope = [](float x, float) { return 0.5f * x; };

  {
    Vector3Type n = ground_normal(flat, 0.f, 0.f);
    check(near(n.x, 0.f) && near(n.y, 1.f) && near(n.z, 0.f),
          "flat normal is up");
    Vector3Type v = align_velocity(Vector3Type{3.f, 4.f, 5.f}, n);
    check(near(v.x, 3.f) && near(v.y, 0.f) && near(v.z, 5.f),
          "flat projection exact");
    check(near(slope_degrees(n), 0.f), "flat slope is 0");
    check(can_climb(n, 0.f), "flat climbable at limit 0");
  }

  {
    Vector3Type n = ground_normal(slope, 2.f, 0.f);
    check(near(n.x, -0.4472136f, 1e-5f) && near(n.y, 0.8944272f, 1e-5f),
          "slope normal tilts into the hill");
    check(near(slope_degrees(n), 26.565051f, 1e-3f), "slope angle");
    Vector3Type v = align_velocity(Vector3Type{1.f, 0.f, 0.f}, n);
    check(near(v.x, 0.8f) && near(v.y, 0.4f) && near(v.z, 0.f),
          "slope projection");
    check(near(v.x * n.x + v.y * n.y + v.z * n.z, 0.f),
          "projected velocity is orthogonal to normal");
    check(can_climb(n, 30.f), "26 deg climbs under a 30 deg limit");
    check(!can_climb(n, 20.f), "26 deg rejected under a 20 deg limit");
    check(!can_climb(n, 0.f), "slope rejected at limit 0");

    Vector3Type start{2.f, 1.f, 0.f};
    Vector3Type next = move_and_snap(start, v, 1.f, slope, 1.f);
    check(near(next.x, 2.8f) && near(next.z, 0.f), "move follows desired x/z");
    check(near(next.y, 1.4f), "move snaps y onto the slope");
  }

  {
    Vector3Type p{4.f, 1.5f, 0.f};
    Vector3Type snapped = snap_to_ground(p, slope, 1.f);
    check(near(snapped.y, 2.f), "snap lands on the ground within max_step");
    Vector3Type clamped = snap_to_ground(p, slope, 0.25f);
    check(near(clamped.y, 1.75f), "snap clamps to max_step above the ground");
    Vector3Type below = snap_to_ground(Vector3Type{4.f, 3.f, 0.f}, slope, 0.25f);
    check(near(below.y, 2.75f), "snap clamps to max_step below the ground");
    Vector3Type flat_snap =
        snap_to_ground(Vector3Type{1.f, -0.5f, 1.f}, flat, 10.f);
    check(near(flat_snap.y, 0.f), "snap onto flat ground");

    HeightSampler wall = [](float, float) { return 10.f; };
    Vector3Type moved = move_and_snap(Vector3Type{0.f, 0.f, 0.f},
                                      Vector3Type{0.f, 0.f, 0.f}, 1.f, wall, 0.5f);
    check(near(moved.y, 0.5f), "move_and_snap clamps a big ground jump");
  }

  {
    // eps <= 0 falls back to the default step instead of breaking the normal.
    Vector3Type zero_eps = ground_normal(flat, 0.f, 0.f, 0.f);
    check(near(zero_eps.x, 0.f) && near(zero_eps.y, 1.f) &&
              near(zero_eps.z, 0.f),
          "eps=0 on flat ground is still up");
    Vector3Type neg_eps = ground_normal(flat, 0.f, 0.f, -0.5f);
    check(near(neg_eps.x, 0.f) && near(neg_eps.y, 1.f) &&
              near(neg_eps.z, 0.f),
          "eps<0 on flat ground is still up (no y-sign flip)");
    Vector3Type slope_default = ground_normal(slope, 2.f, 0.f);
    Vector3Type slope_zero = ground_normal(slope, 2.f, 0.f, 0.f);
    Vector3Type slope_neg = ground_normal(slope, 2.f, 0.f, -1.f);
    check(near(slope_zero.x, slope_default.x) &&
              near(slope_zero.y, slope_default.y) &&
              near(slope_zero.z, slope_default.z),
          "eps=0 matches the default step on a slope");
    check(near(slope_neg.x, slope_default.x) &&
              near(slope_neg.y, slope_default.y) &&
              near(slope_neg.z, slope_default.z),
          "eps<0 matches the default step on a slope");
    check(slope_neg.y > 0.f, "eps<0 never flips the normal downward");
  }

  {
    // Empty sampler never throws: up / unchanged / integrate-without-snap.
    HeightSampler empty;
    Vector3Type n = ground_normal(empty, 1.f, 2.f);
    check(near(n.x, 0.f) && near(n.y, 1.f) && near(n.z, 0.f),
          "empty sampler normal is up");
    Vector3Type p{4.f, 1.5f, 0.f};
    Vector3Type snapped = snap_to_ground(p, empty, 1.f);
    check(near(snapped.x, p.x) && near(snapped.y, p.y) &&
              near(snapped.z, p.z),
          "empty sampler snap returns pos unchanged");
    Vector3Type moved = move_and_snap(Vector3Type{0.f, 0.f, 0.f},
                                      Vector3Type{1.f, 2.f, 3.f}, 1.f, empty,
                                      1.f);
    check(near(moved.x, 1.f) && near(moved.y, 2.f) && near(moved.z, 3.f),
          "empty sampler move integrates without snapping");
  }

  {
    // Negative max_step behaves as 0: no vertical snap, no clamp UB.
    Vector3Type p{4.f, 1.5f, 0.f};
    Vector3Type snapped = snap_to_ground(p, slope, -1.f);
    check(near(snapped.x, p.x) && near(snapped.y, p.y) &&
              near(snapped.z, p.z),
          "negative max_step leaves pos unchanged");
    Vector3Type moved = move_and_snap(Vector3Type{0.f, 0.f, 0.f},
                                      Vector3Type{0.f, 0.f, 0.f}, 1.f,
                                      HeightSampler{[](float, float) {
                                        return 10.f;
                                      }},
                                      -0.5f);
    check(near(moved.y, 0.f), "negative max_step move does not snap");
  }

  {
    // Non-unit normals are normalized first; degenerate reads as flat.
    Vector3Type doubled{0.f, 2.f, 0.f};
    check(near(slope_degrees(doubled), 0.f),
          "scaled-up normal still reports slope 0");
    Vector3Type n = ground_normal(slope, 2.f, 0.f);
    Vector3Type scaled{n.x * 3.f, n.y * 3.f, n.z * 3.f};
    check(near(slope_degrees(scaled), slope_degrees(n)),
          "scaled slope normal reports the same angle");
    check(can_climb(scaled, 30.f) == can_climb(n, 30.f),
          "scaled slope normal climbs the same");
    Vector3Type v_unit =
        align_velocity(Vector3Type{1.f, 0.f, 0.f}, n);
    Vector3Type v_scaled =
        align_velocity(Vector3Type{1.f, 0.f, 0.f}, scaled);
    check(near(v_scaled.x, v_unit.x) && near(v_scaled.y, v_unit.y) &&
              near(v_scaled.z, v_unit.z),
          "scaled normal projects velocity the same");
    Vector3Type zero{0.f, 0.f, 0.f};
    check(near(slope_degrees(zero), 0.f), "degenerate normal reads flat");
    check(can_climb(zero, 30.f), "degenerate normal is climbable");
    check(!can_climb(n, -1.f), "negative climb limit never passes");
    Vector3Type want{1.f, 2.f, 3.f};
    Vector3Type kept = align_velocity(want, zero);
    check(near(kept.x, want.x) && near(kept.y, want.y) &&
              near(kept.z, want.z),
          "degenerate normal leaves velocity unchanged");
  }

  {
    // Compatibility alias: the old terrain_steer namespace still resolves.
    Vector3Type via_alias =
        afterhours::terrain_steer::ground_normal(flat, 0.f, 0.f);
    check(near(via_alias.x, 0.f) && near(via_alias.y, 1.f) &&
              near(via_alias.z, 0.f),
          "terrain_steer alias still resolves");
  }

  std::printf("terrain_steering_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures > 0 ? 1 : 0;
}
