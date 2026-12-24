#include <afterhours/ah.h>

#include <afterhours/src/plugins/e2e_testing/app.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

using namespace afterhours;
using namespace afterhours::testing;

static int tests_run = 0;
static int tests_passed = 0;
static void check(bool cond, const char *expr, int line) {
  tests_run++;
  if (cond)
    tests_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(expr) check((expr), #expr, __LINE__)

static int ticks = 0;
static float last_dt = 0.f;

int main() {
  CHECK(substeps_for_time_scale(4.f) == 4);
  CHECK(substeps_for_time_scale(1.f) == 1);
  CHECK(substeps_for_time_scale(0.5f) == 1);

  auto &entities = EntityHelper::get_entities_for_mod();

  {
    graphics::RunConfig cfg;
    cfg.fixed_dt = 1.f / 60.f;
    CHECK(apply_time_scale(cfg, 4.f) == 4);
    CHECK(cfg.step_count() == 4);

    SystemManager sm;
    sm.register_fixed_update_system([](float dt) {
      ticks++;
      last_dt = dt;
    });
    ticks = 0;
    run_fixed_steps(sm, entities, cfg, 0.100f);
    CHECK(ticks == 4);
    CHECK(last_dt == cfg.fixed_dt);
  }

  {
    graphics::RunConfig cfg;
    cfg.fixed_dt = 1.f / 60.f;
    CHECK(apply_time_scale(cfg, 1.f) == 1);

    SystemManager sm;
    sm.register_fixed_update_system([](float dt) {
      ticks++;
      last_dt = dt;
    });
    ticks = 0;
    run_fixed_steps(sm, entities, cfg, 0.100f);
    CHECK(ticks == 1);
    CHECK(last_dt == cfg.fixed_dt);
  }

  {
    graphics::RunConfig cfg;
    CHECK(apply_time_scale(cfg, 4.f) == 1);
    CHECK(cfg.step_count() == 1);
  }


  // The property dt-scaling loses: the same simulated second, with a key
  // held for its first half, is the same sequence of steps at 1x and at
  // 2x/4x -- same dt every step, the press edge seen once, the hold sampled
  // 30 times, and a charge that caps inside a step landing identically.
  {
    struct Sim {
      int step = 0, presses = 0, held_samples = 0, cleanups = 0;
      float charge = 0.f, cooldown = 0.5f;
      bool was_down = false;
      std::vector<float> dts;
      void update(float dt) {
        dts.push_back(dt);
        const bool down = step < 30; // held for the first half second
        if (down && !was_down) presses++;
        if (down) {
          held_samples++;
          charge = std::min(1.f, charge + dt * 3.f);
        }
        was_down = down;
        const float before = cooldown;
        cooldown -= dt;
        if (before > 0.f && cooldown <= 0.f) cleanups++; // crossing, per step
        step++;
      }
    };
    auto run = [](float scale, int displayed_frames) {
      SubstepDriver d;
      d.fixed_dt = 1.f / 60.f;
      d.time_scale = scale;
      Sim sim;
      int draws = 0;
      for (int f = 0; f < displayed_frames; ++f) {
        d.advance(1.f / 60.f, [&](float dt) { sim.update(dt); });
        draws++; // the caller draws once per displayed frame
      }
      return std::pair{sim, draws};
    };
    auto [one, draws1] = run(1.f, 60);
    for (auto [scale, frames] : {std::pair{2.f, 30}, {4.f, 15}}) {
      auto [fast, draws] = run(scale, frames);
      CHECK(fast.step == 60 && fast.dts == one.dts);
      CHECK(fast.presses == 1 && fast.held_samples == 30);
      CHECK(fast.charge == one.charge && fast.cleanups == 1);
      CHECK(draws == frames && draws < draws1);
    }
    // What scaling dt would have done, for the record: 15 steps of 4dt see
    // the hold 8 times, not 30.
    Sim scaled;
    for (int f = 0; f < 15; ++f) scaled.update(4.f / 60.f);
    CHECK(scaled.held_samples != 30);
  }

  // Fractional scales carry the remainder instead of rounding speed away.
  {
    SubstepDriver d;
    d.fixed_dt = 1.f / 60.f;
    d.time_scale = 2.5f;
    std::string pattern;
    for (int f = 0; f < 8; ++f)
      pattern += std::to_string(d.advance(1.f / 60.f, [](float) {}));
    CHECK(pattern == "23232323" || pattern == "32323232");
    CHECK(d.total_steps() == 20);

    SubstepDriver slow;
    slow.fixed_dt = 1.f / 60.f;
    slow.time_scale = 0.5f;
    int steps = 0;
    for (int f = 0; f < 60; ++f) steps += slow.advance(1.f / 60.f, [](float) {});
    CHECK(steps == 30);
  }

  // A hitch is capped and counted, never a spiral; junk scales read as 1x.
  {
    SubstepDriver d;
    d.fixed_dt = 1.f / 60.f;
    d.time_scale = 4.f;
    d.max_steps = 16;
    CHECK(d.advance(1.0f, [](float) {}) == 16);
    CHECK(d.dropped_steps() == 240 - 16);
    CHECK(d.advance(1.f / 60.f, [](float) {}) == 4); // debt does not replay
    d.reset();
    CHECK(d.dropped_steps() == 0 && d.total_steps() == 0);
    for (float junk : {0.f, -2.f, static_cast<float>(std::nan(""))}) {
      d.time_scale = junk;
      CHECK(d.scale() == 1.f);
    }
    CHECK(d.advance(-1.f, [](float) {}) == 0);
  }

  // Parsed args reach the driver, both spellings.
  {
    char a0[] = "game", a1[] = "--e2e-speed", a2[] = "4";
    char *argv[] = {a0, a1, a2};
    const E2EArgs args = parse_e2e_args(3, argv);
    auto d = SubstepDriver::from_args(args, 1.f / 120.f);
    CHECK(d.time_scale == 4.f && d.fixed_dt == 1.f / 120.f);
    CHECK(d.advance(1.f / 60.f, [](float) {}) == 8); // 120 Hz server at 4x
  }


  // E2EApp carries the driver; tick_scaled steps runner and host together.
  {
    E2EApp app;
    app.driver.fixed_dt = 1.f / 60.f;
    app.driver.time_scale = 4.f;
    int host_steps = 0;
    CHECK(app.tick_scaled(1.f / 60.f, [&](float dt) {
            CHECK(dt == 1.f / 60.f);
            host_steps++;
          }) == 4);
    CHECK(host_steps == 4);
  }

  printf("%d/%d checks passed\n", tests_passed, tests_run);
  return tests_passed == tests_run ? 0 : 1;
}
