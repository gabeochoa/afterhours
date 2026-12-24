// get_fps() under a simulated step, and the perf commands reading it with
// nothing opted into. A fake BackendInterface reports the same dt the real
// headless backends do, (1/target_fps)*time_scale, because the interesting
// cases here -- a zero first frame, uneven windowed dt, a provider winning
// -- aren't ones a real headless backend will produce on demand.
// raylib_headless_fps_test and sokol_headless_fps_test cover the real ones.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_SOKOL)
#define AFTER_HOURS_USE_NONE 1
#endif
#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/graphics_common.h>
#include <afterhours/src/plugins/e2e_testing/e2e_testing.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>

using namespace afterhours;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

// The simulated step the fake backend reports, set per section.
static float step_dt = 1.f / 60.f;
static double simulated = 0.0;

static void install_fake_backend() {
  graphics::BackendInterface iface{};
  iface.init = [](const graphics::Config &cfg) {
    step_dt = (1.f / static_cast<float>(cfg.target_fps)) * cfg.time_scale;
    simulated = 0.0;
    return true;
  };
  iface.shutdown = [] {};
  iface.begin_frame = [] {};
  iface.end_frame = [] { simulated += static_cast<double>(step_dt); };
  iface.get_delta_time = [] { return step_dt; };
  iface.is_headless = [] { return true; };
  iface.get_render_texture = []() -> graphics::RenderTextureType & {
    static graphics::RenderTextureType rt{};
    return rt;
  };
  graphics::register_backend(iface);
}

static void frames(int n) {
  for (int i = 0; i < n; i++) {
    graphics::begin_frame();
    graphics::end_frame();
  }
}

// Dispatch one command through the builtin handlers only: no
// register_perf_commands call and no provider anywhere in this file.
static bool run_command(EntityCollection &ec, const std::string &name,
                        std::vector<std::string> args) {
  SystemManager sm;
  testing::register_builtin_handlers(sm);
  testing::register_cleanup(sm);
  Entity &e = ec.createEntity();
  auto &cmd = e.addComponent<testing::PendingE2ECommand>();
  cmd.name = name;
  cmd.args = std::move(args);
  ec.merge_entity_arrays();
  sm.tick_all(ec.get_entities_for_mod(), step_dt);
  const bool ok = cmd.is_consumed() && cmd.succeeded();
  ec.cleanup();
  return ok;
}

int main() {
  install_fake_backend();
  EntityCollection ec;
  EntityHelper::set_default_collection(&ec);

  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.target_fps = 60;
  cfg.time_scale = 1.f;
  check(graphics::init(cfg), "headless init");
  check(!graphics::measured_fps(), "no frames yet is empty, not 0 fps");
  check(!run_command(ec, "expect_fps_above", {"1"}),
        "expect_fps_above fails honestly before any frame");

  // The host does these in microseconds. If fps came from a wall clock it
  // would be in the thousands, and the sleep below would move it.
  frames(10);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  check(graphics::measured_fps() && near(*graphics::measured_fps(), 60.f),
        "10 frames at a 1/60 step read 60 fps, sleep or no sleep");
  check(!graphics::frame_rate_stats().ready(),
        "ready() still waits for a full window");
  frames(110);
  check(graphics::frame_rate_stats().ready() &&
            near(*graphics::measured_fps(), 60.f),
        "a closed window still reads 60");
  check(run_command(ec, "expect_fps_above", {"59"}),
        "expect_fps_above passes with no provider and no opt-in call");
  check(!run_command(ec, "expect_fps_above", {"61"}),
        "and it can still fail, so the number is really 60");
  check(run_command(ec, "dump_profile", {}),
        "dump_profile reports the frame stats without a provider");
  graphics::shutdown();

  // Time scale is part of the definition: fps counts frames per simulated
  // second, so doubling the step halves it. Someone reading 30 here is
  // seeing the step they configured, not a slow host.
  cfg.time_scale = 2.f;
  check(graphics::init(cfg), "re-init at time scale 2");
  check(!graphics::measured_fps(), "init resets the stats");
  frames(30);
  check(near(*graphics::measured_fps(), 30.f),
        "60 fps at time scale 2 is 30 frames per simulated second");
  check(std::fabs(simulated - 1.0) < 1e-5, "which is the second they spanned");
  graphics::shutdown();

  cfg.target_fps = 144;
  cfg.time_scale = 1.f;
  graphics::init(cfg);
  frames(144);
  check(near(*graphics::measured_fps(), 144.f), "target_fps carries through");
  graphics::shutdown();

  // A windowed dt sequence: a zero first frame, then uneven real dt. The
  // zero must not count as a frame that took no time.
  cfg.target_fps = 60;
  graphics::init(cfg);
  step_dt = 0.f;
  frames(1);
  check(!graphics::measured_fps(), "a zero-dt frame records nothing");
  step_dt = 0.02f;
  frames(25);
  step_dt = 0.01f;
  frames(50);
  check(near(*graphics::measured_fps(), 75.f),
        "75 frames over 1.0s of reported dt average to 75");
  graphics::shutdown();

  // An installed provider still wins over the default.
  graphics::init(cfg);
  frames(60);
  testing::perf_commands::PerfProvider p;
  p.get_fps = []() -> std::optional<float> { return 12.f; };
  testing::perf_commands::set_provider(p);
  check(!run_command(ec, "expect_fps_above", {"59"}),
        "a provider's fps beats the frame stats");
  testing::perf_commands::provider() = testing::perf_commands::PerfProvider{};
  graphics::shutdown();

  EntityHelper::set_default_collection(nullptr);
  printf("headless_fps_test: %d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
