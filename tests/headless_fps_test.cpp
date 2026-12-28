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
  check(run_command(ec, "expect_fps_above", {"59"}),
        "expect_fps_above reads the configured dt with no provider");
  check(!run_command(ec, "expect_fps_above", {"61"}),
        "and it can still fail, so the number is really 60");
  frames(10);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  check(near(graphics::get_delta_time(), 1.f / 60.f),
        "a sleep does not change the simulated dt");
  check(run_command(ec, "dump_profile", {}),
        "dump_profile reports fps without a provider");
  graphics::shutdown();

  cfg.time_scale = 2.f;
  check(graphics::init(cfg), "re-init at time scale 2");
  check(near(1.f / graphics::get_delta_time(), 30.f),
        "60 fps at time scale 2 is 30 frames per simulated second");
  frames(30);
  check(std::fabs(simulated - 1.0) < 1e-5, "which is the second they spanned");
  graphics::shutdown();

  cfg.target_fps = 144;
  cfg.time_scale = 1.f;
  graphics::init(cfg);
  check(near(1.f / graphics::get_delta_time(), 144.f),
        "target_fps carries through");
  graphics::shutdown();

  cfg.target_fps = 60;
  graphics::init(cfg);
  step_dt = 0.f;
  check(!run_command(ec, "expect_fps_above", {"1"}),
        "a zero dt fails honestly instead of inventing a rate");
  graphics::shutdown();

  graphics::init(cfg);
  frames(60);
  testing::perf_commands::PerfProvider p;
  p.get_fps = []() -> std::optional<float> { return 12.f; };
  testing::perf_commands::set_provider(p);
  check(!run_command(ec, "expect_fps_above", {"59"}),
        "a provider's fps beats the dt default");
  testing::perf_commands::provider() = testing::perf_commands::PerfProvider{};
  graphics::shutdown();

  EntityHelper::set_default_collection(nullptr);
  printf("headless_fps_test: %d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
