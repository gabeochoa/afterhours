// circle_segments_raylib_test.cpp
// Hanabi #78, raylib half. Sokol's fixed 32 chords were the filed symptom,
// but raylib's disc isn't radius-adaptive either: in 5.5 DrawCircle and
// DrawCircleV both call DrawCircleSector(center, radius, 0, 360, 36), and
// DrawCircleLinesV steps ten degrees at a time for the same 36. Ours now
// passes the shared count, and emits the outline itself, because
// DrawCircleSectorLines draws the two radii unconditionally.
//
// That outline is the reason this suite exists. Hand-emitted line pairs can
// go wrong in ways a count function can't show -- a stray radius, a gap
// where the loop should close, the wrong texture left bound -- so the checks
// read the frame back. sokol_geometry_test covers the arithmetic and the
// sokol pixels.

#include <afterhours/src/arc_segments.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static constexpr int W = 200;
static constexpr int H = 200;
static const Color kWhite{255, 255, 255, 255};

template <typename Draw> static std::vector<uint8_t> render(Draw draw) {
  g::begin_frame();
  g::clear_background(Color{0, 0, 0, 255});
  draw();
  g::end_frame();
  auto shot = capture_render_texture_rgba(g::get_render_texture());
  return shot ? shot->pixels : std::vector<uint8_t>{};
}

static bool lit(const std::vector<uint8_t> &px, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * W + x) * 4;
  return px.size() == static_cast<size_t>(W) * H * 4 && px[i] > 127;
}

// Pixels inside the true circle a shape left unpainted, plus the ones it
// painted outside. Half a pixel of slack, since the boundary pixels belong
// to rasterisation.
static long deficit(const std::vector<uint8_t> &px, float cx, float cy,
                    float r, long &outside) {
  long missing = 0;
  outside = 0;
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      const double d = std::hypot(x + 0.5 - cx, y + 0.5 - cy);
      if (d <= r - 0.5 && !lit(px, x, y)) missing++;
      if (d >= r + 0.5 && lit(px, x, y)) outside++;
    }
  return missing;
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "circle segments raylib test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  // A stretch of a big rim, as in the sokol suite: the flats only matter past
  // r=52, and the target is 200x200.
  const float cx = -160.f, cy = -160.f, r = 330.f;
  long outside_new = 0, outside_old = 0;
  auto now = render([&] { draw_circle_v({cx, cy}, r, kWhite); });
  // 36 is what DrawCircleV asked DrawCircleSector for, so this is the old
  // disc rather than an approximation of it.
  auto was = render([&] { draw_circle_sector({cx, cy}, r, 0.f, 360.f, 36, kWhite); });
  const long missing_new = deficit(now, cx, cy, r, outside_new);
  const long missing_old = deficit(was, cx, cy, r, outside_old);
  std::printf("  r=330 rim deficit: raylib's 36 chords %ld px, adaptive (%d) "
              "%ld px; outside %ld/%ld\n",
              missing_old, arc::segments_for_radius(r), missing_new,
              outside_old, outside_new);
  check(missing_old > 30, "raylib's 36 chords really did cut the rim");
  check(missing_new * 3 < missing_old, "adaptive chords put the rim back");
  check(outside_new == 0, "and don't paint outside the circle");

  // A ring or sector that asks us to pick gets the disc's rim. Raylib's own
  // heuristic asked for 26 chords here, fewer than its disc.
  auto ring = render(
      [&] { draw_ring_segment(cx, cy, 0.f, r, 0.f, 360.f, 0, kWhite); });
  auto sector =
      render([&] { draw_circle_sector({cx, cy}, r, 0.f, 360.f, 0, kWhite); });
  long ring_differs = 0, sector_differs = 0;
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      if (lit(ring, x, y) != lit(now, x, y)) ring_differs++;
      if (lit(sector, x, y) != lit(now, x, y)) sector_differs++;
    }
  std::printf("  rim disagreement with the disc: ring %ld px, sector %ld px\n",
              ring_differs, sector_differs);
  check(ring_differs == 0, "a ring shares the disc's rim");
  check(sector_differs == 0, "so does a sector");

  // The outline we emit ourselves: on the circle, closed, and with nothing
  // running from the centre to the rim.
  auto outline = render([] { draw_circle_lines_v({100.f, 100.f}, 90.f, kWhite); });
  long rim = 0, stray = 0;
  bool interior_lit = false;
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++)
      if (lit(outline, x, y)) {
        rim++;
        const double d = std::hypot(x + 0.5 - 100.0, y + 0.5 - 100.0);
        if (std::abs(d - 90.0) > 1.5) stray++;
        if (d < 80.0) interior_lit = true;
      }
  std::printf("  outline r=90: %ld px, %ld off the circle\n", rim, stray);
  check(rim > 300, "the outline paints a whole circumference");
  check(stray == 0, "every outline pixel sits on the circle");
  check(!interior_lit, "no radius runs from the centre to the rim");
  // Closure at four compass points, since a loop that stops one chord short
  // still paints most of a circle.
  const auto near_lit = [&](int x, int y) {
    for (int dy = -1; dy <= 1; dy++)
      for (int dx = -1; dx <= 1; dx++)
        if (lit(outline, x + dx, y + dy)) return true;
    return false;
  };
  check(near_lit(190, 100) && near_lit(10, 100) && near_lit(100, 10) &&
            near_lit(100, 190),
        "the outline closes at all four compass points");

  // The int spellings go through the same paths and keep their centre.
  auto int_disc = render([] { draw_circle(100, 100, 90.f, kWhite); });
  long outside_int = 0;
  check(deficit(int_disc, 100.f, 100.f, 90.f, outside_int) == 0 &&
            outside_int == 0,
        "draw_circle covers its circle");
  auto int_lines = render([] { draw_circle_lines(100, 100, 90.f, kWhite); });
  long int_differs = 0;
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++)
      if (lit(int_lines, x, y) != lit(outline, x, y)) int_differs++;
  check(int_differs == 0, "draw_circle_lines matches the float spelling");

  // An explicit count is still the caller's polygon.
  auto octagon = render(
      [] { draw_ring_segment(100.f, 100.f, 0.f, 90.f, 0.f, 360.f, 8, kWhite); });
  long outside_oct = 0;
  check(deficit(octagon, 100.f, 100.f, 90.f, outside_oct) > 500,
        "an explicit count still draws that polygon");

  // Small discs went from raylib's 36 chords to sokol's 32. Nothing visible
  // should move at UI sizes, and this is that claim in pixels.
  auto dot = render([] { draw_circle_v(Vector2Type{15.5f, 15.5f}, 3.7f, kWhite); });
  long outside_dot = 0;
  check(deficit(dot, 15.5f, 15.5f, 3.7f, outside_dot) == 0 && outside_dot == 0,
        "the 3.7px dot still covers its circle exactly");

  g::shutdown();
  std::printf("circle_segments_raylib_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures ? 1 : 0;
}
