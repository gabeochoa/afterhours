// The real-backend half of headless_fps_test: sokol headless used to
// hardcode a 1/60 step, so a 30 fps time-scaled run simulated at 60 and
// get_fps() agreed with it. One session per process (Metal can't
// re-init), so this picks values that can't pass by accident.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#include <cmath>
#include <cstdio>

namespace g = afterhours::graphics;
static int checks = 0, failures = 0;
static void check(bool c, const char *what) {
  checks++;
  if (!c) { failures++; std::fprintf(stderr, "  FAIL: %s\n", what); }
}
static bool near(double a, double b) { return std::fabs(a - b) < 0.01; }

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  cfg.target_fps = 30;
  cfg.time_scale = 2.f;
  if (!g::init(cfg)) {
    std::printf("sokol headless unavailable, skipping\n");
    return 0;
  }
  check(g::get_fps() == 0.f, "no frames yet reads 0, not a guessed 60");
  check(near(g::get_delta_time(), 1.0 / 15.0), "dt is (1/30)*2");
  check(near(g::get_frame_time(), 1.0 / 15.0), "frame time agrees");
  for (int i = 0; i < 15; i++) {
    g::begin_frame();
    g::end_frame();
  }
  std::printf("  fps %.2f simulated %.3fs\n", g::get_fps(), g::get_time());
  check(near(g::get_fps(), 15.0), "15 frames per simulated second");
  check(near(g::get_time(), 1.0), "over one simulated second");
  g::shutdown();
  std::printf("sokol_headless_fps_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures ? 1 : 0;
}
