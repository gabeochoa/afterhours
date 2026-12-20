#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <filesystem>
#include <format>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>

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
  std::string results_json;
  int capture_scale = 1;
  // Names this parser claimed, so a strict game rejects only what is left
  // instead of hand-copying the library's list and falling behind it.
  std::set<std::string> consumed_flags;
  std::string error;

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

enum class E2EFlag {
  Enabled,
  Script,
  ScriptDir,
  ScreenshotDir,
  Timeout,
  Slow,
  SlowDelay,
  UpdateBaselines,
  Headless,
  Quiet,
  TimeScale,
  CaptureInterval,
  ResultsJSON,
  CaptureScale
};

struct E2EFlagSpec {
  std::string_view name;
  E2EFlag flag;
  std::string_view value_name;
  bool enables_e2e;
  std::string_view help;

  bool takes_value() const { return !value_name.empty(); }
};

// The one table parse_e2e_args, should_run_e2e, strict CLI help, and their
// tests all read. Adding a flag here is what keeps a strict game working.
inline constexpr std::array<E2EFlagSpec, 17> E2E_FLAG_SPECS{{
    {"--e2e", E2EFlag::Enabled, "", true, "Run e2e scripts"},
    {"--test-mode", E2EFlag::Enabled, "", true, "Run e2e scripts"},
    {"--test-script", E2EFlag::Script, "<path>", true, "Run one e2e script"},
    {"--test-script-dir", E2EFlag::ScriptDir, "<dir>", true,
     "Run every e2e script in a directory"},
    {"--screenshot-dir", E2EFlag::ScreenshotDir, "<dir>", false,
     "Write screenshots here"},
    {"--timeout", E2EFlag::Timeout, "<seconds>", false, "Per-script timeout"},
    {"--e2e-timeout", E2EFlag::Timeout, "<seconds>", false,
     "Per-script timeout"},
    {"--slow", E2EFlag::Slow, "", false, "Pause between script commands"},
    {"--slow-delay", E2EFlag::SlowDelay, "<seconds>", false,
     "Pause this long between script commands"},
    {"--update-baselines", E2EFlag::UpdateBaselines, "", false,
     "Rewrite screenshot baselines"},
    {"--headless", E2EFlag::Headless, "", false, "Run without a window"},
    {"--quiet", E2EFlag::Quiet, "", false, "Quieten logging"},
    {"--time-scale", E2EFlag::TimeScale, "<factor>", false,
     "Run simulated time this much faster"},
    // Kart's spelling of the same knob. Both accepted rather than making one
    // project rename its scripts.
    {"--e2e-speed", E2EFlag::TimeScale, "<factor>", false,
     "Run simulated time this much faster"},
    {"--capture-interval", E2EFlag::CaptureInterval, "<frames>", false,
     "Capture every N frames"},
    {"--results-json", E2EFlag::ResultsJSON, "<path>", false,
     "Write results as JSON here"},
    {"--capture-scale", E2EFlag::CaptureScale, "<factor>", false,
     "Capture at this density"},
}};

inline const E2EFlagSpec *find_e2e_flag(std::string_view name) {
  for (const auto &spec : E2E_FLAG_SPECS)
    if (spec.name == name)
      return &spec;
  return nullptr;
}

namespace harness_detail {
template <typename T>
std::optional<T> parse_number(const std::string &v) {
  size_t used = 0;
  T out{};
  try {
    out = std::is_same_v<T, int> ? static_cast<T>(std::stoi(v, &used))
                                 : static_cast<T>(std::stof(v, &used));
  } catch (...) {
    return std::nullopt;
  }
  if (used != v.size() || (std::is_floating_point_v<T> && !std::isfinite(out)))
    return std::nullopt;
  return out;
}

inline std::string apply_e2e_flag(E2EArgs &args, const E2EFlagSpec &spec,
                                  const std::string &value) {
  args.consumed_flags.insert(std::string(spec.name));
  const auto number = [&](auto &out) {
    using T = std::decay_t<decltype(out)>;
    const auto parsed = parse_number<T>(value);
    if (parsed)
      out = *parsed;
    return parsed.has_value();
  };
  bool ok = true;
  switch (spec.flag) {
  case E2EFlag::Enabled:
    args.enabled = true;
    break;
  case E2EFlag::Script:
    args.script_path = value;
    args.enabled = true;
    break;
  case E2EFlag::ScriptDir:
    args.script_dir = value;
    args.enabled = true;
    break;
  case E2EFlag::ScreenshotDir:
    args.screenshot_dir = value;
    break;
  case E2EFlag::Timeout:
    ok = number(args.timeout_seconds);
    break;
  case E2EFlag::Slow:
    args.slow_mode = true;
    break;
  case E2EFlag::SlowDelay:
    ok = number(args.slow_delay);
    args.slow_mode = ok;
    break;
  case E2EFlag::UpdateBaselines:
    args.update_baselines = true;
    break;
  case E2EFlag::Headless:
    args.headless = true;
    break;
  case E2EFlag::Quiet:
    args.quiet = true;
    break;
  case E2EFlag::TimeScale:
    ok = number(args.time_scale);
    break;
  case E2EFlag::CaptureInterval:
    ok = number(args.capture_interval);
    break;
  case E2EFlag::ResultsJSON:
    args.results_json = value;
    break;
  case E2EFlag::CaptureScale: {
    int scale = 1;
    ok = number(scale);
    if (ok)
      args.capture_scale = scale > 1 ? scale : 1;
    break;
  }
  }
  return ok ? std::string{}
            : std::format("{}: '{}' is not a number", spec.name, value);
}
} // namespace harness_detail

inline bool should_run_e2e(int argc, char *argv[]) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--")
      return false;
    const std::string key = arg.substr(0, arg.find('='));
    const auto *spec = find_e2e_flag(key);
    if (!spec)
      continue;
    if (spec->enables_e2e)
      return true;
    if (spec->takes_value() && arg.find('=') == std::string::npos)
      ++i;
  }
  return false;
}

inline E2EArgs parse_e2e_args(int argc, char *argv[]) {
  E2EArgs args;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--")
      break;
    const auto eq = arg.find('=');
    const std::string key =
        eq == std::string::npos ? arg : arg.substr(0, eq);
    const auto *spec = find_e2e_flag(key);
    if (!spec)
      continue;
    std::string value;
    if (spec->takes_value()) {
      if (eq != std::string::npos)
        value = arg.substr(eq + 1);
      else if (i + 1 < argc)
        value = argv[++i];
      if (value.empty()) {
        args.error = std::format("{} requires a value", key);
        log_error("{}", args.error);
        return args;
      }
    }
    args.error = harness_detail::apply_e2e_flag(args, *spec, value);
    if (!args.error.empty()) {
      log_error("{}", args.error);
      return args;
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
