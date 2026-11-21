// game_runner_test.cpp
// A minimal game runs N headless frames through the one game::run call:
// setup once, fixed-step updates, one draw per frame, cleanup once.
// Sokol headless is the backend that can draw with no window; the raylib
// build (game_runner_raylib_test) exercises the same header and the same
// step/chaining contract through the raylib RunConfig path.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/game.h>

#include <cstdio>
#include <string>

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

int main() {
#if defined(AFTER_HOURS_USE_RAYLIB)
  printf("=== game::run one-call runner (raylib) ===\n\n");
#else
  printf("=== game::run one-call runner ===\n\n");
#endif

  int setups = 0, updates = 0, draws = 0, cleanups = 0;
  int user_inits = 0, user_cleanups = 0, user_frames = 0;
  float moved = 0.f;

  afterhours::game::Config cfg;
  cfg.run.title = "game_runner_test";
  cfg.run.display = afterhours::graphics::DisplayMode::Headless;
  cfg.run.width = 320;
  cfg.run.height = 180;
  cfg.run.fixed_dt = 1.f / 60.f;
  cfg.run.sim_steps = 2;
  // User RunConfig hooks chain with setup/cleanup; the frame hook is owned
  // by the runner and must never fire.
  cfg.run.init = [&] { user_inits++; };
  cfg.run.cleanup = [&] { user_cleanups++; };
  cfg.run.frame = [&] { user_frames++; };
  cfg.max_frames = 5;
  cfg.setup = [&] { setups++; };
  cfg.update = [&](float dt) {
    updates++;
    moved += 60.f * dt; // 60px/s at the fixed step is 1px per update
  };
  cfg.draw = [&] {
    draws++;
#if !defined(AFTER_HOURS_USE_RAYLIB)
    afterhours::draw_rectangle(RectangleType{moved, 10.f, 8.f, 8.f},
                               afterhours::Color{255, 120, 0, 255});
#endif
  };
  cfg.cleanup = [&] { cleanups++; };

  const int rc = afterhours::game::run(cfg);

  check(rc == 0, "run returns 0 unconditionally");
  check(setups == 1, "setup ran exactly once");
  check(user_inits == 1, "cfg.run.init chains with setup (ran once)");
  check(draws == 5, "draw ran once per frame for max_frames frames");
  check(updates == 10, "update ran sim_steps times per frame at fixed_dt");
  check(moved > 9.9f && moved < 10.1f, "fixed steps moved the ball 10px");
  check(cleanups == 1, "cleanup ran exactly once");
  check(user_cleanups == 1, "cfg.run.cleanup chains with cleanup (ran once)");
  check(user_frames == 0, "cfg.run.frame is owned by the runner (ignored)");

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
