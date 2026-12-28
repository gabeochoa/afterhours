#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <span>

namespace afterhours::frame_loop {

enum class Mode { Continuous, OnDemand };

struct Stats {
  uint64_t requests = 0;
  uint64_t frames_run = 0;
  uint64_t frames_skipped = 0;
};

namespace detail {
struct State {
  std::mutex mutex;
  std::condition_variable cv;
  Mode mode = Mode::Continuous;
  bool requested = false;
  Stats stats;
};
inline State &state() {
  static State s;
  return s;
}
} // namespace detail

inline void set_mode(Mode mode) {
  auto &s = detail::state();
  {
    std::lock_guard lock(s.mutex);
    s.mode = mode;
  }
  s.cv.notify_all();
}

inline Mode mode() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.mode;
}

inline void request_frame() {
  auto &s = detail::state();
  {
    std::lock_guard lock(s.mutex);
    s.requested = true;
    s.stats.requests++;
  }
  s.cv.notify_all();
}

inline bool frame_requested() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.requested;
}

inline bool consume_frame_request() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  const bool granted = s.requested;
  s.requested = false;
  return granted;
}

inline bool wait_for_frame_request(int timeout_ms) {
  auto &s = detail::state();
  std::unique_lock lock(s.mutex);
  auto ready = [&s] { return s.requested || s.mode == Mode::Continuous; };
  s.cv.wait_for(lock, std::chrono::milliseconds(timeout_ms), ready);
  return ready();
}

inline void note_frame(bool ran) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  (ran ? s.stats.frames_run : s.stats.frames_skipped)++;
}

inline Stats stats() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.stats;
}

inline void reset_stats() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.stats = {};
  s.requested = false;
}

struct CadenceDecision {
  bool admitted = false;
  double dt = 0.0; // seconds since the previous admitted frame
};

struct CadenceStats {
  uint64_t callbacks = 0;
  uint64_t admitted = 0;
  uint64_t skipped = 0;
};

// Pure admission decision from the sokol callback, driven headlessly.
class CadenceDriver {
public:
  CadenceDriver() = default;
  CadenceDriver(Mode mode, int target_fps) { configure(mode, target_fps); }

  void configure(Mode mode, int target_fps) {
    mode_ = mode;
    target_fps_ = target_fps;
    elapsed_ = 0.0;
    stats_ = {};
  }

  // Production seeds elapsed at one period so the first callback can admit.
  void prime() {
    if (period() > 0.0)
      elapsed_ = period();
  }

  // Sokol passes its live globals per callback (its tests set them directly).
  CadenceDecision on_callback(double callback_dt, bool requested, Mode mode,
                              int target_fps) {
    mode_ = mode;
    target_fps_ = target_fps;
    return on_callback(callback_dt, requested);
  }

  CadenceDecision on_callback(double callback_dt, bool requested = false) {
    stats_.callbacks++;
    if (callback_dt > 0.0)
      elapsed_ += callback_dt;
    const bool admitted =
        mode_ == Mode::OnDemand
            ? requested
            : period() <= 0.0 || elapsed_ >= period() - 1e-12;
    if (!admitted) {
      stats_.skipped++;
      return {};
    }
    stats_.admitted++;
    const double dt = elapsed_;
    elapsed_ = 0.0;
    return {true, dt};
  }

  [[nodiscard]] CadenceStats cadence_stats() const { return stats_; }

private:
  [[nodiscard]] double period() const {
    return target_fps_ > 0 ? 1.0 / static_cast<double>(target_fps_) : 0.0;
  }

  Mode mode_ = Mode::Continuous;
  int target_fps_ = 0;
  double elapsed_ = 0.0;
  CadenceStats stats_;
};

template <typename FrameFn>
inline CadenceStats drive_headless_cadence(CadenceDriver &driver,
                                           std::span<const double> callback_dts,
                                           std::span<const bool> requested,
                                           FrameFn &&frame) {
  for (size_t i = 0; i < callback_dts.size(); i++) {
    const auto decision = driver.on_callback(
        callback_dts[i], i < requested.size() ? requested[i] : false);
    if (decision.admitted)
      frame(static_cast<float>(decision.dt));
  }
  return driver.cadence_stats();
}

struct FixedStepStats {
  uint64_t frames = 0;
  uint64_t steps = 0;
  uint64_t dropped_steps = 0;
  double dropped_seconds = 0.0;
  // Remainder as a fraction of one step, for render interpolation.
  float alpha = 0.f;
};

struct FixedAdvance {
  uint64_t run = 0;
  uint64_t dropped = 0;
};

// The one accumulator: dropped time is not debt, only the sub-step
// remainder survives a clamp. max_steps <= 0 means no clamp.
inline FixedAdvance advance_fixed(double &accumulator, double wall_dt,
                                  double step, int max_steps) {
  if (step <= 0.0 || !std::isfinite(step) || !std::isfinite(wall_dt) ||
      wall_dt <= 0.0)
    return {};
  accumulator += wall_dt;
  // Epsilon for sums landing a hair under a whole step.
  const auto wanted =
      static_cast<uint64_t>(std::floor((accumulator + step * 1e-6) / step));
  if (wanted == 0)
    return {};
  accumulator -= static_cast<double>(wanted) * step;
  if (accumulator < 0.0 && accumulator > -step * 1e-6)
    accumulator = 0.0;
  const uint64_t run = max_steps <= 0
                           ? wanted
                           : std::min<uint64_t>(
                                 wanted, static_cast<uint64_t>(max_steps));
  return {run, wanted - run};
}

class FixedTimestep {
public:
  FixedTimestep() = default;
  FixedTimestep(double step_seconds, int max_steps) {
    configure(step_seconds, max_steps);
  }

  void configure(double step_seconds, int max_steps) {
    step_ = step_seconds > 0.0 && std::isfinite(step_seconds)
                ? step_seconds
                : 0.0;
    max_steps_ = std::max(1, max_steps);
    reset();
  }

  void reset() {
    accumulator_ = 0.0;
    stats_ = {};
  }

  int advance(double wall_dt) {
    stats_.frames++;
    const FixedAdvance advanced =
        advance_fixed(accumulator_, wall_dt, step_, max_steps_);
    stats_.steps += advanced.run;
    stats_.dropped_steps += advanced.dropped;
    stats_.dropped_seconds += static_cast<double>(advanced.dropped) * step_;
    publish_remainder();
    return static_cast<int>(advanced.run);
  }

  [[nodiscard]] FixedStepStats stats() const { return stats_; }

private:
  void publish_remainder() {
    stats_.alpha =
        step_ > 0.0
            ? static_cast<float>(std::clamp(accumulator_ / step_, 0.0, 1.0))
            : 0.f;
  }

  double step_ = 0.0;
  int max_steps_ = 5;
  double accumulator_ = 0.0;
  FixedStepStats stats_;
};

} // namespace afterhours::frame_loop
