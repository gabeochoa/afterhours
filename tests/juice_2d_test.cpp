#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>

#include <afterhours/src/plugins/juice_2d.h>

#include <cmath>
#include <cstdio>

using namespace afterhours;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what);
  }
}
static bool near(float a, float b, float eps = 1e-4f) {
  return std::fabs(a - b) < eps;
}

int main() {
  // Squash
  ImpactSquash squash;
  const RectangleType body{100.f, 200.f, 40.f, 60.f};
  check(squash.scale().x == 1.f && squash.scale().y == 1.f,
        "at rest, exactly 1");
  squash.trigger(0.35f, 0.4f);
  const auto impact = squash.scale();
  std::printf("  impact scale %.3f x %.3f\n", impact.x, impact.y);
  check(near(impact.y, 0.65f) && impact.x > 1.4f,
        "impact loses the asked height and spreads");
  check(near(impact.x * impact.y, 1.f), "volume is preserved");
  const auto squashed = squash.apply(body);
  check(near(squashed.y + squashed.height, 260.f),
        "feet stay on the ground");
  check(near(squashed.x + squashed.width * 0.5f, 120.f),
        "and the body stays centred");
  squash.tick(0.2f); // half way: cosine is -1, so it stretches
  check(squash.scale().y > 1.f && squash.scale().x < 1.f,
        "the rebound stretches");
  squash.tick(0.2f);
  check(!squash.active() && squash.scale().y == 1.f,
        "and it ends at exactly 1, not asymptotically");
  squash.trigger(0.2f, 0.4f);
  squash.tick(0.3f);
  squash.trigger(0.35f, 0.4f);
  check(near(squash.scale().y, 0.65f), "a second landing restarts it");
  squash.trigger(5.f, 0.4f);
  check(squash.scale().y >= 0.2f, "an absurd strength clamps");
  squash.clear();
  check(squash.scale().y == 1.f, "clear rests it");

  // Altitude shadow
  const auto grounded = compute_altitude_shadow_2d({200.f, 400.f}, 400.f, 30.f);
  check(grounded.visible() && near(grounded.radius_x, 30.f) &&
            near(grounded.alpha, 0.35f),
        "on the ground: footprint, full alpha");
  const auto risen = compute_altitude_shadow_2d({200.f, 240.f}, 400.f, 30.f);
  std::printf("  shadow at 160px: r=%.1f alpha=%.3f\n", risen.radius_x,
              risen.alpha);
  check(risen.center.x == 200.f && risen.center.y == 400.f,
        "the shadow stays under the object, on the ground");
  check(risen.radius_x > grounded.radius_x && risen.alpha < grounded.alpha,
        "and spreads while it fades");
  check(risen.radius_y < risen.radius_x, "flat, because it is a floor");
  check(!compute_altitude_shadow_2d({200.f, 0.f}, 400.f, 30.f).visible(),
        "gone at max altitude, not a smudge that still draws");
  check(compute_altitude_shadow_2d({200.f, 999.f}, 400.f, 30.f).altitude ==
            0.f,
        "below the ground is on the ground");

  clear_draw_calls();
  draw_altitude_shadow_2d(risen);
  check(draw_calls().size() == 192,
        "eight rings of triangles reach the recording backend");
  clear_draw_calls();
  draw_altitude_shadow_2d(compute_altitude_shadow_2d({0.f, 0.f}, 400.f, 30.f));
  check(draw_calls().empty(), "an invisible shadow draws nothing");

  // Offscreen marker
  const RectangleType view{0.f, 0.f, 800.f, 450.f};
  check(!compute_offscreen_edge_marker({400.f, 200.f}, view),
        "on screen needs no marker");
  check(!compute_offscreen_edge_marker({0.f, 0.f}, view),
        "the edge itself is on screen");
  const auto above = compute_offscreen_edge_marker({500.f, -120.f}, view);
  check(above && above->position.x == 500.f && above->position.y == 24.f,
        "a ball above gets a marker above where it will land");
  check(above && near(above->direction.y, -1.f) && near(above->direction.x, 0.f),
        "pointing straight up");
  check(above && above->tip.y < above->position.y,
        "with the tip toward the ball");
  check(above && near(above->distance, 144.f),
        "and a distance a label can use");
  const auto corner = compute_offscreen_edge_marker({1000.f, -200.f}, view);
  check(corner && corner->position.x == 776.f && corner->position.y == 24.f,
        "a corner target clamps to the inset corner");
  check(corner && corner->direction.x > 0.f && corner->direction.y < 0.f,
        "and points diagonally, along the real direction");
  check(corner &&
            near(std::sqrt(corner->direction.x * corner->direction.x +
                           corner->direction.y * corner->direction.y),
                 1.f),
        "direction is a unit vector");
  const auto below = compute_offscreen_edge_marker({400.f, 600.f}, view);
  check(below && below->tip.y > below->position.y, "below points down");
  check(!compute_offscreen_edge_marker({400.f, 200.f}, {0.f, 0.f, 0.f, 0.f}),
        "an empty viewport has no edge to mark");

  clear_draw_calls();
  check(draw_offscreen_edge_marker({500.f, -120.f}, view, Color{255, 0, 0, 255}),
        "draw reports that it drew");
  check(draw_calls().size() == 1 && draw_calls()[0].op == "triangle",
        "one triangle");
  clear_draw_calls();
  check(!draw_offscreen_edge_marker({400.f, 200.f}, view,
                                    Color{255, 0, 0, 255}) &&
            draw_calls().empty(),
        "and nothing on screen");

  std::printf("juice_2d_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures > 0 ? 1 : 0;
}
