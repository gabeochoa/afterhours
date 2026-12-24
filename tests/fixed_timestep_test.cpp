// fixed_timestep_test.cpp
// Wall-clock dt is not reproducible: endless-dance-chaos ran one script twice
// and got 64 agents then 76. --time-scale made it worse by multiplying dt, so
// speed has to come from more steps, never a bigger one.

#define AFTER_HOURS_USE_RAYLIB

#include <afterhours/src/graphics.h>
#include <cmath>
#include <vector>

#include <cstdio>
#include <string>

using afterhours::graphics::RunConfig;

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
  printf("=== fixed timestep ===\n\n");

  // Unset: wall clock, as before.
  {
    RunConfig cfg;
    printf("  default:        %d step(s) of %.4fs\n", cfg.step_count(),
           cfg.step_dt(0.020f));
    check(cfg.step_count() == 1 && cfg.step_dt(0.020f) == 0.020f,
          "with no fixed_dt it is one step of the wall clock");
  }

  {
    RunConfig cfg;
    check(cfg.step_count() == 1 && cfg.step_dt(0.010f, 4.f) == 0.040f,
          "time_scale still stretches a wall-clock frame");
  }

  // Fixed: the step is the step, whatever the frame took.
  {
    RunConfig cfg;
    cfg.fixed_dt = 1.f / 60.f;
    const float slow = cfg.step_dt(0.100f);
    const float fast = cfg.step_dt(0.001f);
    printf("  fixed, 100ms:   %.5fs\n", slow);
    printf("  fixed, 1ms:     %.5fs\n", fast);
    check(slow == fast, "a slow frame and a fast one step by the same amount");
    check(slow == cfg.fixed_dt, "and that amount is the one asked for");
  }

  // Speed comes from more steps, not a longer one.
  {
    RunConfig cfg;
    cfg.fixed_dt = 1.f / 60.f;
    cfg.sim_steps = 12;
    printf("  fixed, 12 steps: %d step(s) of %.5fs\n", cfg.step_count(),
           cfg.step_dt(0.016f));
    check(cfg.step_count() == 12, "sim_steps is how many times to step");
    check(cfg.step_dt(0.016f) == cfg.fixed_dt,
          "and each one is still fixed_dt, not 12x it");
  }

  // time_scale must not touch a fixed step: silent, different numbers.
  {
    RunConfig cfg;
    cfg.fixed_dt = 1.f / 60.f;
    const float plain = cfg.step_dt(0.016f, 1.f);
    const float scaled = cfg.step_dt(0.016f, 60.f);
    printf("  time_scale 60:  %.5fs\n", scaled);
    check(scaled == plain,
          "time_scale does not stretch a fixed step, it would change behaviour");
  }

  {
    RunConfig cfg;
    cfg.fixed_dt = 1.f / 60.f;
    cfg.sim_steps = 0;
    check(cfg.step_count() >= 1,
          "sim_steps of 0 still steps once rather than freezing");
  }

  // The accumulator itself: remainder, clamp, dropped accounting.
  {
    using afterhours::frame_loop::FixedTimestep;
    FixedTimestep clock(0.01, 3);
    check(clock.advance(0.0) == 0, "no wall time, no step");
    check(clock.advance(0.005) == 0, "half a step is kept, not rounded");
    check(std::fabs(clock.stats().alpha - 0.5f) < 1e-6f,
          "alpha is the remainder of a step");
    check(clock.advance(0.005) == 1, "the other half completes it");
    check(clock.advance(0.025) == 2, "a slow frame runs whole steps");
    check(clock.advance(1.0) == 3, "a hitch clamps instead of spiralling");
    const auto stats = clock.stats();
    printf("  clamp: %llu steps, %llu dropped (%.3fs)\n",
           (unsigned long long)stats.steps,
           (unsigned long long)stats.dropped_steps, stats.dropped_seconds);
    // 1.005s was owed at the hitch: 100 steps, 3 run, 97 dropped, and
    // the sub-step remainder is all that survives.
    check(stats.dropped_steps == 97, "dropped steps are counted exactly");
    check(std::fabs(stats.dropped_seconds - 0.97) < 1e-9,
          "dropped time is accounted in seconds");
    check(clock.advance(0.005) == 1,
          "the next frame does not repay the hitch, only the remainder");
    check(clock.advance(-1.0) == 0 && clock.advance(std::nan("")) == 0,
          "a clock going backwards or NaN simulates nothing");
  }

  // Through graphics::run, headless, with a clock the test owns: the
  // same wiring a window gets, without sleeping through a hitch.
  {
    RunConfig cfg;
    cfg.display = afterhours::graphics::DisplayMode::Headless;
    cfg.fixed_dt = 0.01f;
    cfg.max_fixed_steps = 3;
    afterhours::frame_loop::FixedStepStats stats;
    cfg.fixed_step_stats = &stats;
    const std::vector<double> times = {0.0, 0.005, 0.015, 0.105, 0.110};
    std::size_t at = 0;
    cfg.fixed_now = [&] { return times[std::min(at, times.size() - 1)]; };
    int updates = 0;
    int frames = 0;
    float seen_dt = 0.f;
    cfg.fixed_update = [&](float dt) {
      updates++;
      seen_dt = dt;
    };
    cfg.frame = [&] {
      frames++;
      at++;
      if (frames >= (int)times.size())
        afterhours::graphics::request_quit();
    };
    afterhours::graphics::run(cfg);
    printf("  run: %d frames, %d updates, %llu dropped\n", frames, updates,
           (unsigned long long)stats.dropped_steps);
    check(frames == 5, "frame draws once per backend frame, steps or not");
    // 0 + 0 + 1 + clamped 3 + 1 (the remainder) = 5.
    check(updates == 5, "fixed_update runs the accumulator's steps");
    check(seen_dt == cfg.fixed_dt, "every step is exactly fixed_dt");
    check(stats.frames == 5 && stats.steps == 5 && stats.dropped_steps == 6,
          "run publishes frames, steps, and the clamp's dropped steps");
  }

  // sim_steps is a time multiplier on the accumulator path, and the
  // clamp scales with it.
  {
    RunConfig cfg;
    cfg.display = afterhours::graphics::DisplayMode::Headless;
    cfg.fixed_dt = 0.01f;
    cfg.sim_steps = 4;
    cfg.max_fixed_steps = 2;
    afterhours::frame_loop::FixedStepStats stats;
    cfg.fixed_step_stats = &stats;
    double now = 0.0;
    cfg.fixed_now = [&] { return now; };
    int updates = 0;
    int frames = 0;
    cfg.fixed_update = [&](float) { updates++; };
    cfg.frame = [&] {
      frames++;
      now += 0.01;
      if (frames >= 3)
        afterhours::graphics::request_quit();
    };
    afterhours::graphics::run(cfg);
    check(updates == 8 && stats.dropped_steps == 0,
          "4x speed is four times the steps, not three quarters dropped");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
