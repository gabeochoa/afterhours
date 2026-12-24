// The reported bug itself: RaylibHeadless get_fps() was raylib::GetFPS(),
// and raylib's frame timer never ticks without a window, so it read 0 for
// the whole run. get_frame_time() had the same hole.
#include <afterhours/src/graphics.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

using namespace afterhours;
static int checks = 0, failures = 0;
static void check(bool c, const char *what) {
  checks++;
  if (!c) { failures++; std::fprintf(stderr, "  FAIL: %s\n", what); }
}
static bool near(double a, double b) { return std::fabs(a - b) < 0.01; }
static void frames(int n) {
  for (int i = 0; i < n; i++) {
    graphics::begin_frame();
    graphics::end_frame();
  }
}

int main() {
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  cfg.target_fps = 60;
  graphics::raylib_backend::ensure_registered();
  check(graphics::init(cfg), "headless init");
  check(graphics::get_fps() == 0.f, "no frames yet reads 0");
  check(near(graphics::get_frame_time(), 1.0 / 60.0),
        "frame time is the simulated step, not 0");
  frames(60);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  std::printf("  fps %.2f simulated %.3fs\n", graphics::get_fps(),
              graphics::get_time());
  check(near(graphics::get_fps(), 60.0), "60 frames at 1/60 read 60 fps");
  check(near(graphics::get_time(), 1.0), "over one simulated second");
  graphics::shutdown();

  cfg.time_scale = 2.f;
  check(graphics::init(cfg), "re-init at time scale 2");
  frames(30);
  check(near(graphics::get_fps(), 30.0),
        "time scale 2 halves frames per simulated second");
  graphics::shutdown();

  std::printf("raylib_headless_fps_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures ? 1 : 0;
}
