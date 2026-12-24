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
  // Multiplies the host's dt. Note this does NOT change wait_frames, which
  // counts ticks; it changes `wait <seconds>`.
  float time_scale = 1.0f;
  int capture_interval = 0;
  // --record-video pipes rendered frames to an encoder instead of
  // writing a PNG per frame. capture_interval says every Nth rendered
  // frame goes in (0 or 1 means all of them), and record_fps is what
  // the encoder is told those frames are, so the two together are the
  // whole timing story: a 60fps loop with --capture-interval 2 and
  // --record-fps 30 records half its frames as a 30fps video.
  std::string record_video;
  int record_fps = 30;
  std::string record_encoder = "ffmpeg";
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
    } else if (key == "--record-video") {
      args.record_video = value();
    } else if (key == "--record-fps") {
      args.record_fps = std::stoi(value());
    } else if (key == "--record-encoder") {
      args.record_encoder = value();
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

inline void configure_runner(E2ERunner &runner, const E2EArgs &args) {
  runner.set_timeout(args.timeout_seconds);
  if (args.slow_mode)
    runner.set_slow_mode(true, args.slow_delay);
  if (!args.results_json.empty())
    runner.set_results_path(args.results_json);
}

} // namespace testing
} // namespace afterhours
