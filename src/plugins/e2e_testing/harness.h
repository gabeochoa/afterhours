#pragma once

#include <algorithm>
#include <cassert>
#include <cmath>
#include <filesystem>
#include <string>

#include "../../graphics_common.h"
#include "runner.h"

namespace afterhours {
namespace testing {

// The library shipped an e2e engine and no wiring, so every consumer wrote the
// same argument parser. Four of them did, and they drifted: kart wants
// --screenshot-dir and --e2e-speed that wm never had, cartographer asked for a
// shared command pack, pong for registration it does not have to repeat.
//
// Only the app-specific part stays in the app: which systems to register, and
// what a screenshot does with its name. Everything here is the same everywhere.
struct E2EArgs {
  bool enabled = false;
  std::string script_path;
  std::string script_dir;
  // Where `screenshot <name>` should write. Empty means the app decides, which
  // is what every app was hardcoding.
  std::string screenshot_dir;
  float timeout_seconds = 30.0f;
  bool slow_mode = false;
  float slow_delay = 0.5f;
  bool update_baselines = false;
  bool headless = false;
  bool quiet = false;
  // How much simulated time one displayed frame covers. It never multiplies
  // a dt: SubstepDriver below runs more fixed steps of the same size, so
  // `wait_frames` still counts ticks and `wait <seconds>` still means
  // simulated seconds.
  float time_scale = 1.0f;
  int capture_interval = 0;
  std::string results_json;
  int capture_scale = 1;

  // For RunConfig::display, so a consumer need not map the bool themselves.
  graphics::DisplayMode display_mode() const {
    return headless ? graphics::DisplayMode::Headless
                    : graphics::DisplayMode::Windowed;
  }

  void apply_to(graphics::Config &cfg) const {
    cfg.hidpi = capture_scale > 1;
    if (capture_scale > 1)
      cfg.hidpi_scale = capture_scale;
  }
  void apply_to(graphics::RunConfig &cfg) const {
    cfg.capture_scale = capture_scale;
  }
};

inline bool should_run_e2e(int argc, char *argv[]) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    const std::string key = arg.substr(0, arg.find('='));
    if (key == "--e2e" || key == "--test-mode" || key == "--test-script" ||
        key == "--test-script-dir")
      return true;
  }
  return false;
}

inline E2EArgs parse_e2e_args(int argc, char *argv[]) {
  E2EArgs args;
  const auto next = [&](int &i) -> std::string {
    return (i + 1 < argc) ? argv[++i] : std::string{};
  };

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    const auto eq = arg.find('=');
    const std::string key =
        eq == std::string::npos ? arg : arg.substr(0, eq);
    const auto value = [&]() -> std::string {
      return eq == std::string::npos ? next(i) : arg.substr(eq + 1);
    };
    if (key == "--e2e" || key == "--test-mode") {
      args.enabled = true;
    } else if (key == "--test-script") {
      args.script_path = value();
      args.enabled = true;
    } else if (key == "--test-script-dir") {
      args.script_dir = value();
      args.enabled = true;
    } else if (key == "--screenshot-dir") {
      args.screenshot_dir = value();
    } else if (key == "--timeout" || key == "--e2e-timeout") {
      args.timeout_seconds = std::stof(value());
    } else if (key == "--slow") {
      args.slow_mode = true;
    } else if (key == "--slow-delay") {
      args.slow_delay = std::stof(value());
      args.slow_mode = true;
    } else if (key == "--update-baselines") {
      args.update_baselines = true;
    } else if (key == "--headless") {
      args.headless = true;
    } else if (key == "--quiet") {
      args.quiet = true;
      // --e2e-speed is kart's spelling of the same knob. Both accepted rather
      // than making one project rename its scripts.
    } else if (arg == "--time-scale" || arg == "--e2e-speed") {
      args.time_scale = std::stof(next(i));
    } else if (arg == "--capture-interval") {
      args.capture_interval = std::stoi(next(i));
    } else if (arg == "--results-json") {
      args.results_json = next(i);
    } else if (key == "--time-scale" || key == "--e2e-speed") {
      args.time_scale = std::stof(value());
    } else if (key == "--capture-interval") {
      args.capture_interval = std::stoi(value());
    } else if (key == "--capture-scale") {
      const int scale = std::stoi(value());
      args.capture_scale = scale > 1 ? scale : 1;
    }
  }
  return args;
}

// Resolve where `screenshot <name>` writes. Falls back to the app's own
// default when --screenshot-dir was not given.
inline std::string screenshot_path(const E2EArgs &args, const std::string &name,
                                   const std::string &fallback_dir) {
  const std::string dir = args.screenshot_dir.empty() ? fallback_dir
                                                      : args.screenshot_dir;
  if (dir.empty())
    return name + ".png";
  return (std::filesystem::path(dir) / (name + ".png")).string();
}

inline int count_e2e_scripts(const std::string &dir) {
  if (dir.empty() || !std::filesystem::is_directory(dir))
    return 0;
  int count = 0;
  for (const auto &entry : std::filesystem::directory_iterator(dir))
    if (entry.path().extension() == ".e2e")
      ++count;
  return count;
}

inline int substeps_for_time_scale(float time_scale) {
  return std::max(1, static_cast<int>(std::lround(time_scale)));
}

inline int apply_time_scale(graphics::RunConfig &cfg, float time_scale) {
  // fixed_dt is a runtime RunConfig field, not a compile-time constant, so a
  // static_assert cannot check it. A negative value is never legitimate (0
  // means variable dt), so assert loudly instead of silently selecting
  // variable-dt mode.
  assert(cfg.fixed_dt >= 0.f &&
         "fixed_dt must not be negative; 0 selects variable dt");
  if (cfg.fixed_dt > 0.f)
    cfg.sim_steps = std::max(1, cfg.sim_steps) * substeps_for_time_scale(time_scale);
  return cfg.step_count();
}

inline void run_fixed_steps(SystemManager &sm, Entities &entities,
                            const graphics::RunConfig &cfg, float wall_dt) {
  const float dt = cfg.step_dt(wall_dt);
  for (int i = 0; i < cfg.step_count(); ++i)
    sm.fixed_tick(entities, dt);
}


// The supported --time-scale semantic: substep, never scale dt.
//
// Enlarging dt is the version every consumer tries first and it breaks the
// same two things each time -- a cleanup that only runs when a timer crosses
// zero inside one step, and key-hold/input timing sampled once per enlarged
// step. Running the fixed step more often keeps every step byte-for-byte the
// step the game ships; 4x is four of them per displayed frame, drawn once.
//
//   testing::SubstepDriver driver =
//       testing::SubstepDriver::from_args(args, 1.f / 60.f);
//   // per displayed frame:
//   driver.advance(wall_dt, [&](float dt) {
//     e2e.tick(dt);        // commands and injected input, per step
//     game.update(dt);     // the client; tick a 120 Hz server twice here
//   });
//   game.draw();           // once, however many steps ran
//
// Fractional scales carry their remainder (2.5x alternates 2 and 3 steps,
// 0.5x steps every other frame) instead of rounding to a different speed.
// A hitch is capped at max_steps and the excess is dropped and counted,
// rather than spiralling into ever longer frames; a test that cares can
// assert dropped_steps() == 0.
struct SubstepDriver {
  float fixed_dt = 1.f / 60.f;
  float time_scale = 1.f;
  int max_steps = 32;

  static SubstepDriver from_args(const E2EArgs &args, float fixed_dt) {
    SubstepDriver d;
    d.fixed_dt = fixed_dt;
    d.time_scale = args.time_scale;
    return d;
  }

  [[nodiscard]] float scale() const {
    return std::isfinite(time_scale) && time_scale > 0.f ? time_scale : 1.f;
  }
  [[nodiscard]] int dropped_steps() const { return dropped_; }
  [[nodiscard]] long long total_steps() const { return total_; }
  void reset() {
    remainder_ = 0.0;
    dropped_ = 0;
    total_ = 0;
  }

  // Runs `step(fixed_dt)` for the simulated time wall_dt covers at this
  // scale. Returns how many steps ran (0 is legitimate below 1x).
  template <typename StepFn> int advance(float wall_dt, StepFn &&step) {
    if (!(fixed_dt > 0.f) || !std::isfinite(wall_dt) || wall_dt <= 0.f)
      return 0;
    remainder_ += static_cast<double>(wall_dt) * scale();
    // The epsilon is for 60 additions of 1/60 landing a hair under 1.0,
    // which would otherwise drop the last step of every second.
    long long want = static_cast<long long>(
        remainder_ / static_cast<double>(fixed_dt) + 1e-4);
    remainder_ -= static_cast<double>(want) * fixed_dt;
    if (remainder_ < 0.0) remainder_ = 0.0;
    const long long cap = std::max(1, max_steps);
    if (want > cap) {
      dropped_ += static_cast<int>(want - cap);
      want = cap;
    }
    for (long long i = 0; i < want; ++i) step(fixed_dt);
    total_ += want;
    return static_cast<int>(want);
  }

 private:
  double remainder_ = 0.0;
  int dropped_ = 0;
  long long total_ = 0;
};

inline void configure_runner(E2ERunner &runner, const E2EArgs &args) {
  runner.set_timeout(args.timeout_seconds);
  if (args.slow_mode)
    runner.set_slow_mode(true, args.slow_delay);
  if (!args.results_json.empty())
    runner.set_results_path(args.results_json);
}

} // namespace testing
} // namespace afterhours
