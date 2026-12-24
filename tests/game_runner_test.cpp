// Sokol headless drives loop; raylib headless has no GL context.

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

#if defined(AFTER_HOURS_USE_RAYLIB)
int main() {
  printf("=== game::run one-call runner (raylib) ===\n\n");

  {
    afterhours::graphics::RunConfig rc;
    rc.fixed_dt = 1.f / 60.f;
    rc.sim_steps = 2;
    check(rc.step_count() == 2, "step_count follows sim_steps at fixed_dt");
    check(rc.step_dt(1.f / 30.f) == 1.f / 60.f,
          "step_dt returns fixed_dt regardless of wall dt");
  }
  {
    const afterhours::graphics::RunConfig rc;
    check(rc.step_count() == 1, "default RunConfig steps once per frame");
    check(rc.step_dt(0.5f) == 0.5f, "default step_dt passes wall dt through");
  }
  {
    afterhours::game::Config cfg;
    check(cfg.max_frames == 0, "max_frames defaults to run-until-close");
    check(cfg.clear, "clear defaults on");
    check(!cfg.setup && !cfg.update && !cfg.draw && !cfg.cleanup,
          "callbacks default to null");
    check(!cfg.run.init && !cfg.run.frame && !cfg.run.cleanup,
          "embedded RunConfig hooks default to null");
    int setups = 0;
    cfg.setup = [&] { setups++; };
    cfg.setup();
    check(setups == 1, "setup callback is invocable on the config");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
#else
int main() {
  printf("=== game::run one-call runner ===\n\n");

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
    afterhours::draw_rectangle(RectangleType{moved, 10.f, 8.f, 8.f},
                               afterhours::Color{255, 120, 0, 255});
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
#endif
