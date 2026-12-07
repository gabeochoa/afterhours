#include <afterhours/src/plugins/character3d.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
using namespace afterhours;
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

static CharacterMotor motor_at(float x, float y, float z) {
  CharacterMotor m;
  m.position = {x, y, z};
  m.grounded = true;
  return m;
}

int main() {
  const float dt = 0.1f;
  auto flat = [](float, float) { return 0.f; };
  {
    CharacterMotor m = motor_at(0.f, 0.f, 0.f);
    for (int i = 0; i < 10; i++) m.update(dt, {1.f, 0.f, 0.f}, 3.f, flat);
    check(near(m.position.x, 3.f), "flat walk covers speed * time");
    check(near(m.position.y, 0.f) && m.grounded, "flat walk stays grounded");
  }
  {
    auto ramp60 = [](float x, float) { return x * 1.7320508f; };
    CharacterMotor m = motor_at(0.f, 0.f, 0.f);
    m.max_slope_deg = 45.f;
    for (int i = 0; i < 10; i++) m.update(dt, {1.f, 0.f, 0.f}, 3.f, ramp60);
    check(near(m.position.x, 0.f), "slope beyond the limit refuses uphill");
    auto ramp20 = [](float x, float) { return x * 0.3639702f; };
    CharacterMotor g = motor_at(0.f, 0.f, 0.f);
    g.max_slope_deg = 45.f;
    for (int i = 0; i < 10; i++) g.update(dt, {1.f, 0.f, 0.f}, 3.f, ramp20);
    check(g.position.x > 2.9f && g.grounded, "walkable slope climbs");
    check(near(g.position.y, g.position.x * 0.3639702f, 1e-3f),
          "climbing follows the slope height");
  }
  {
    auto ledge = [](float x, float) { return x >= 1.f ? 0.4f : 0.f; };
    CharacterMotor m = motor_at(0.f, 0.f, 0.f);
    for (int i = 0; i < 10; i++) m.update(dt, {1.f, 0.f, 0.f}, 3.f, ledge);
    check(m.position.x > 1.f && near(m.position.y, 0.4f) && m.grounded,
          "step-up climbs a ledge within step height");
    auto wall = [](float x, float) { return x >= 1.f ? 1.f : 0.f; };
    CharacterMotor b = motor_at(0.f, 0.f, 0.f);
    for (int i = 0; i < 10; i++) b.update(dt, {1.f, 0.f, 0.f}, 3.f, wall);
    check(b.position.x < 1.f && near(b.position.y, 0.f),
          "a ledge taller than step height blocks");
  }
  {
    CharacterMotor m;
    m.position = {0.f, 5.f, 0.f};
    bool landed = false;
    for (int i = 0; i < 200 && !landed; i++) {
      m.update(dt, {}, 0.f, flat);
      landed = m.grounded;
    }
    check(landed && near(m.position.y, 0.f), "falling lands grounded");
    check(near(m.velocity.y, 0.f), "landing zeroes fall speed");
  }
  {
    auto cliff = [](float x, float) { return x < 1.f ? 2.f : 0.f; };
    CharacterMotor m = motor_at(0.f, 2.f, 0.f);
    bool saw_airborne = false;
    for (int i = 0; i < 100; i++) {
      m.update(dt, {1.f, 0.f, 0.f}, 3.f, cliff);
      if (!m.grounded) saw_airborne = true;
    }
    check(saw_airborne, "walking off an edge goes airborne");
    check(m.grounded && near(m.position.y, 0.f), "and lands on the floor below");
  }
  {
    auto hills = [](float x, float z) { return 0.3f * std::sin(x) + 0.2f * std::cos(z); };
    auto run = [&] {
      CharacterMotor m = motor_at(0.f, hills(0.f, 0.f), 0.f);
      for (int i = 0; i < 50; i++) m.update(dt, {1.f, 0.f, 0.5f}, 2.f, hills);
      return m.position;
    };
    Vector3Type a = run(), b = run();
    check(a.x == b.x && a.y == b.y && a.z == b.z, "same steps, same path");
  }

  {
    GroundHit g = sample_ground(flat, 2.f, 3.f, 45.f);
    check(near(g.height, 0.f), "sample_ground flat height");
    check(near(g.normal.x, 0.f) && near(g.normal.y, 1.f) && near(g.normal.z, 0.f),
          "sample_ground flat normal is up");
    check(near(g.slope_deg, 0.f) && g.walkable, "sample_ground flat slope");

    auto plane45 = [](float x, float) { return x; };
    GroundHit p = sample_ground(plane45, 1.f, 0.f, 46.f);
    float inv2 = 1.f / std::sqrt(2.f);
    check(near(p.height, 1.f), "sample_ground plane45 height");
    check(near(p.normal.x, -inv2) && near(p.normal.y, inv2) && near(p.normal.z, 0.f),
          "sample_ground plane45 normal");
    check(near(p.slope_deg, 45.f, 1e-3f) && p.walkable, "sample_ground plane45 slope");
    check(!sample_ground(plane45, 1.f, 0.f, 44.f).walkable,
          "sample_ground walkable honours the limit");

    auto ramp60 = [](float x, float) { return x * 1.7320508f; };
    GroundHit s = sample_ground(ramp60, 2.f, 0.f, 45.f);
    check(near(s.slope_deg, 60.f, 1e-2f) && !s.walkable, "sample_ground steep slope");
    check(near(s.normal.x, -0.8660254f, 1e-4f) && near(s.normal.y, 0.5f, 1e-4f),
          "sample_ground steep normal");
    Vector3Type n = heightfield_normal(ramp60, 2.f, 0.f);
    check(near(n.x, s.normal.x) && near(n.y, s.normal.y),
          "heightfield_normal matches sample_ground");
    check(near(heightfield_slope_deg(n), s.slope_deg, 1e-3f),
          "heightfield_slope_deg matches sample_ground");

    auto zslope = [](float, float z) { return 2.f * z; };
    GroundHit z = sample_ground(zslope, 0.f, 1.f, 70.f);
    check(near(z.height, 2.f) && near(z.normal.y, 0.4472136f) &&
              near(z.normal.z, -0.8944272f),
          "sample_ground z-slope normal");
    check(near(z.slope_deg, 63.43495f, 1e-3f) && z.walkable,
          "sample_ground z-slope degrees");
  }
  {
    float t20 = 0.3639702f;
    Heightfield field(6, 3, 1.f,
                      {0, t20, 2 * t20, 3 * t20, 4 * t20, 5 * t20,
                       0, t20, 2 * t20, 3 * t20, 4 * t20, 5 * t20,
                       0, t20, 2 * t20, 3 * t20, 4 * t20, 5 * t20});
    check(field.valid() && near(field.sample_height(2.5f, 1.f), 2.5f * t20),
          "Heightfield bilinear sample");
    Vector3Type border = field.normal_at(0.f, 1.f);
    Vector3Type inner = field.normal_at(2.f, 1.f);
    check(near(border.x, inner.x) && near(border.y, inner.y),
          "Heightfield border normal keeps the slope");
    GroundHit g = sample_ground(field, 2.f, 1.f, 45.f);
    check(near(g.slope_deg, 20.f, 1e-2f) && g.walkable,
          "sample_ground over a Heightfield");
    CharacterMotor m = motor_at(0.f, 0.f, 1.f);
    m.max_slope_deg = 45.f;
    for (int i = 0; i < 10; i++) m.update(dt, {1.f, 0.f, 0.f}, 3.f, field);
    check(m.position.x > 2.9f && m.grounded &&
              near(m.position.y, field.sample_height(m.position.x, 1.f), 1e-3f),
          "motor climbs a Heightfield slope");
  }
  {
    auto ramp20 = [](float x, float) { return x * 0.3639702f; };
    CharacterMotor m = motor_at(3.f, 3.f * 0.3639702f, 0.f);
    m.max_slope_deg = 45.f;
    for (int i = 0; i < 10; i++) m.update(dt, {-1.f, 0.f, 0.f}, 3.f, ramp20);
    check(near(m.position.x, 0.f, 1e-3f) && m.grounded,
          "downhill walkable slope descends grounded");
    check(near(m.position.y, m.position.x * 0.3639702f, 1e-3f),
          "descending follows the slope height");
  }
  {
    auto ramp60 = [](float x, float) { return x * 1.7320508f; };
    CharacterMotor m;
    m.position = {3.5f, 3.5f * 1.7320508f, 0.f};
    m.max_slope_deg = 45.f;
    float max_x = m.position.x;
    for (int i = 0; i < 20; i++) {
      m.update(dt, {1.f, 0.f, 0.f}, 3.f, ramp60);
      max_x = std::max(max_x, m.position.x);
    }
    check(near(max_x, 3.5f), "airborne uphill into steep ground is refused");
    check(m.position.x < 3.f && !m.grounded,
          "airborne steep contact slides downhill ungrounded");
    check(near(m.position.y, m.position.x * 1.7320508f, 1e-3f),
          "slide stays on the surface without sticking");
  }
  {
    auto valley = [](float x, float) { return std::fabs(x) * 1.7320508f; };
    CharacterMotor m;
    m.position = {-3.f, 3.f * 1.7320508f, 0.f};
    m.max_slope_deg = 45.f;
    float max_x = m.position.x, min_y = m.position.y;
    for (int i = 0; i < 60; i++) {
      m.update(dt, {1.f, 0.f, 0.f}, 3.f, valley);
      max_x = std::max(max_x, m.position.x);
      min_y = std::min(min_y, m.position.y);
    }
    check(min_y < 0.35f, "steep downhill reaches the valley floor");
    check(max_x < 0.6f && m.position.y < 1.f,
          "steep uphill out of the valley is refused");
  }

  std::printf("character3d: %d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
