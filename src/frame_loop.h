#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace afterhours::frame_loop {

// Frame scheduler: Immediate (coalesced, lands early once), Periodic and
// Continuous keyed standing demands, over Mode base (Continuous adds its
// own, OnDemand nothing). target_fps caps regular frames in both modes.
// Thread-safe except CadenceDriver (host loop).

enum class Mode { Continuous, OnDemand };

enum class FrameReason : std::uint32_t {
  None = 0,
  Explicit = 1u << 0,  // request_frame() with nothing more specific to say
  Input = 1u << 1,     // a key, button, wheel, character or pointer edge
  Window = 1u << 2,    // resize, exposure, focus, activation
  Async = 1u << 3,     // worker, future, stream or file work finished
  Animation = 1u << 4, // something is moving
  Timer = 1u << 5,     // a periodic demand or a deadline came due
  State = 1u << 6,     // app state changed outside a frame
};

constexpr FrameReason operator|(FrameReason a, FrameReason b) {
  return static_cast<FrameReason>(static_cast<std::uint32_t>(a) |
                                  static_cast<std::uint32_t>(b));
}
constexpr FrameReason operator&(FrameReason a, FrameReason b) {
  return static_cast<FrameReason>(static_cast<std::uint32_t>(a) &
                                  static_cast<std::uint32_t>(b));
}
constexpr FrameReason &operator|=(FrameReason &a, FrameReason b) {
  a = a | b;
  return a;
}
constexpr bool any(FrameReason reasons) { return reasons != FrameReason::None; }
constexpr bool contains(FrameReason reasons, FrameReason flag) {
  return (reasons & flag) != FrameReason::None;
}

enum class CadenceClass { Immediate, Periodic, Continuous };

// Base = Continuous mode nobody asked for, apart for idle logs.
enum class Admission { None, Immediate, Periodic, Continuous, Base };

struct CadenceDemand {
  CadenceClass cadence = CadenceClass::Continuous;
  double interval_seconds = 0.0; // Periodic only
  FrameReason reason = FrameReason::Explicit;
};

struct AdmissionInput {
  FrameReason immediate_reasons = FrameReason::None;
  bool continuous = false;
  FrameReason continuous_reasons = FrameReason::None;
  double periodic_interval = 0.0;
  FrameReason periodic_reasons = FrameReason::None;

  void add_immediate(FrameReason reason) { immediate_reasons |= reason; }
  void add_continuous(FrameReason reason) {
    continuous = true;
    continuous_reasons |= reason;
  }
  void add_periodic(double interval_seconds, FrameReason reason) {
    if (!(interval_seconds > 0.0))
      return;
    if (periodic_interval == 0.0 || interval_seconds < periodic_interval)
      periodic_interval = interval_seconds;
    periodic_reasons |= reason;
  }
  void add_demand(const CadenceDemand &demand) {
    if (demand.cadence == CadenceClass::Continuous)
      add_continuous(demand.reason);
    else if (demand.cadence == CadenceClass::Periodic)
      add_periodic(demand.interval_seconds, demand.reason);
    else
      add_immediate(demand.reason);
  }
};

struct Stats {
  uint64_t requests = 0;
  uint64_t frames_run = 0;
  uint64_t frames_skipped = 0;
};

inline double now_seconds() {
  static const auto origin = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                       origin)
      .count();
}

struct CadenceDecision {
  bool admitted = false;
  double dt = 0.0; // seconds since the previous admitted frame
  Admission admission = Admission::None;
  FrameReason reasons = FrameReason::None;
};

struct CadenceStats {
  uint64_t callbacks = 0;
  uint64_t admitted = 0;
  uint64_t skipped = 0;
};

namespace detail {
struct State {
  std::mutex mutex;
  std::condition_variable cv;
  Mode mode = Mode::Continuous;
  FrameReason pending = FrameReason::None;
  std::map<std::string, CadenceDemand> demands;
  uint64_t generation = 0;
  std::function<void()> wake_handler;
  Stats stats;
  CadenceDecision last_decision;
};
inline State &state() {
  static State s;
  return s;
}

// Mutex released: CV for sleeping hosts, handler for platform callbacks.
inline void notify_wake() {
  auto &s = state();
  s.cv.notify_all();
  std::function<void()> handler;
  {
    std::lock_guard lock(s.mutex);
    handler = s.wake_handler;
  }
  if (handler)
    handler();
}

inline AdmissionInput input_locked(const State &s) {
  AdmissionInput input;
  input.immediate_reasons = s.pending;
  for (const auto &[key, demand] : s.demands) {
    (void)key;
    input.add_demand(demand);
  }
  return input;
}
} // namespace detail

inline void set_mode(Mode mode) {
  auto &s = detail::state();
  {
    std::lock_guard lock(s.mutex);
    s.mode = mode;
    s.generation++;
  }
  detail::notify_wake();
}

inline Mode mode() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.mode;
}

// One handler; any thread, so it hops to UI itself.
inline void set_wake_handler(std::function<void()> handler) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.wake_handler = std::move(handler);
}

inline uint64_t generation() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.generation;
}

// One frame next callback, every mode; worker-safe, no ECS.
inline void request_frame(FrameReason reason = FrameReason::Explicit) {
  auto &s = detail::state();
  {
    std::lock_guard lock(s.mutex);
    s.pending |= any(reason) ? reason : FrameReason::Explicit;
    s.stats.requests++;
    s.generation++;
  }
  detail::notify_wake();
}

inline bool frame_requested() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return any(s.pending);
}

inline FrameReason pending_reasons() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.pending;
}

inline FrameReason consume_frame_reasons() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  const FrameReason granted = s.pending;
  s.pending = FrameReason::None;
  return granted;
}

inline bool consume_frame_request() {
  return any(consume_frame_reasons());
}

// Standing Immediate refused: it would admit forever.
inline bool set_cadence_demand(std::string_view key, CadenceDemand demand) {
  if (key.empty() || demand.cadence == CadenceClass::Immediate)
    return false;
  if (demand.cadence == CadenceClass::Periodic &&
      !(demand.interval_seconds > 0.0))
    return false;
  if (!any(demand.reason))
    demand.reason = demand.cadence == CadenceClass::Periodic
                        ? FrameReason::Timer
                        : FrameReason::Animation;
  auto &s = detail::state();
  {
    std::lock_guard lock(s.mutex);
    s.demands[std::string(key)] = demand;
    s.generation++;
  }
  detail::notify_wake();
  return true;
}

inline bool request_periodic(std::string_view key, double interval_seconds,
                             FrameReason reason = FrameReason::Timer) {
  return set_cadence_demand(
      key, {CadenceClass::Periodic, interval_seconds, reason});
}

inline bool request_continuous(std::string_view key,
                               FrameReason reason = FrameReason::Animation) {
  return set_cadence_demand(key, {CadenceClass::Continuous, 0.0, reason});
}

inline bool clear_cadence_demand(std::string_view key) {
  auto &s = detail::state();
  bool existed = false;
  {
    std::lock_guard lock(s.mutex);
    existed = s.demands.erase(std::string(key)) > 0;
    if (existed)
      s.generation++;
  }
  if (existed)
    detail::notify_wake();
  return existed;
}

inline void clear_cadence_demands() {
  auto &s = detail::state();
  {
    std::lock_guard lock(s.mutex);
    if (s.demands.empty())
      return;
    s.demands.clear();
    s.generation++;
  }
  detail::notify_wake();
}

inline std::map<std::string, CadenceDemand> cadence_demands() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.demands;
}

inline AdmissionInput admission_input() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return detail::input_locked(s);
}

inline AdmissionInput take_admission_input() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  AdmissionInput input = detail::input_locked(s);
  s.pending = FrameReason::None;
  return input;
}

inline bool wait_for_frame_request(int timeout_ms) {
  auto &s = detail::state();
  std::unique_lock lock(s.mutex);
  auto ready = [&s] {
    return any(s.pending) || s.mode == Mode::Continuous;
  };
  s.cv.wait_for(lock, std::chrono::milliseconds(timeout_ms), ready);
  return ready();
}

inline bool wait_for_change(int timeout_ms, uint64_t since) {
  auto &s = detail::state();
  std::unique_lock lock(s.mutex);
  auto changed = [&s, since] { return s.generation != since; };
  if (timeout_ms > 0)
    s.cv.wait_for(lock, std::chrono::milliseconds(timeout_ms), changed);
  return changed();
}

inline void note_frame(bool ran) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  (ran ? s.stats.frames_run : s.stats.frames_skipped)++;
}

inline void note_decision(const CadenceDecision &decision) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  (decision.admitted ? s.stats.frames_run : s.stats.frames_skipped)++;
  if (decision.admitted)
    s.last_decision = decision;
}

inline CadenceDecision last_frame_decision() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.last_decision;
}

inline Stats stats() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.stats;
}

// Demands survive: counters reset must not withdraw timers.
inline void reset_stats() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.stats = {};
  s.pending = FrameReason::None;
}

class CadenceDriver {
public:
  CadenceDriver() = default;
  CadenceDriver(Mode mode, int target_fps) { configure(mode, target_fps); }

  void configure(Mode mode, int target_fps) {
    mode_ = mode;
    target_fps_ = target_fps;
    elapsed_ = 0.0;
    now_ = 0.0;
    anchored_ = false;
    stats_ = {};
  }

  // Production seeds elapsed at one period so the first callback can admit.
  void prime() {
    if (cap_period() > 0.0)
      elapsed_ = cap_period();
  }

  void retarget(Mode mode, int target_fps) {
    mode_ = mode;
    target_fps_ = target_fps;
  }

  // Sokol passes its live globals per callback (its tests set them directly).
  CadenceDecision on_callback(double callback_dt, bool requested, Mode mode,
                              int target_fps) {
    retarget(mode, target_fps);
    return on_callback(callback_dt, requested);
  }

  CadenceDecision on_callback(double callback_dt, bool requested = false) {
    AdmissionInput input;
    if (requested)
      input.add_immediate(FrameReason::Explicit);
    return on_callback(callback_dt, input);
  }

  CadenceDecision on_callback(double callback_dt, const AdmissionInput &input) {
    if (callback_dt > 0.0) {
      elapsed_ += callback_dt;
      now_ += callback_dt;
    }
    return decide(input);
  }

  // First stamp anchors, credits no startup time.
  CadenceDecision on_callback_at(double now, const AdmissionInput &input) {
    if (!anchored_) {
      anchored_ = true;
      now_ = now;
      return decide(input);
    }
    const double callback_dt = now > now_ ? now - now_ : 0.0;
    elapsed_ += callback_dt;
    now_ = now;
    return decide(input);
  }

  CadenceDecision on_callback_at(double now, const AdmissionInput &input,
                                 Mode mode, int target_fps) {
    retarget(mode, target_fps);
    return on_callback_at(now, input);
  }

  // Sleep length, or nullopt if only a request can produce a frame.
  [[nodiscard]] std::optional<double>
  seconds_until_next_frame(const AdmissionInput &input) const {
    if (any(input.immediate_reasons))
      return 0.0;
    const auto regular = regular_period(input);
    if (!regular)
      return std::nullopt;
    const double left = regular->period - elapsed_;
    return left > 0.0 ? left : 0.0;
  }

  [[nodiscard]] CadenceStats cadence_stats() const { return stats_; }
  [[nodiscard]] double now() const { return now_; }
  [[nodiscard]] double elapsed() const { return elapsed_; }
  [[nodiscard]] Mode mode() const { return mode_; }
  [[nodiscard]] int target_fps() const { return target_fps_; }

private:
  struct Regular {
    double period = 0.0;
    Admission admission = Admission::None;
    FrameReason reasons = FrameReason::None;
  };

  [[nodiscard]] double cap_period() const {
    return target_fps_ > 0 ? 1.0 / static_cast<double>(target_fps_) : 0.0;
  }

  [[nodiscard]] std::optional<Regular>
  regular_period(const AdmissionInput &input) const {
    Regular regular;
    if (input.continuous) {
      regular = {0.0, Admission::Continuous, input.continuous_reasons};
    } else if (mode_ == Mode::Continuous) {
      regular = {0.0, Admission::Base, FrameReason::None};
    } else if (input.periodic_interval > 0.0) {
      regular = {input.periodic_interval, Admission::Periodic,
                 input.periodic_reasons};
    } else {
      return std::nullopt;
    }
    if (regular.period < cap_period())
      regular.period = cap_period();
    return regular;
  }

  CadenceDecision decide(const AdmissionInput &input) {
    stats_.callbacks++;
    Admission admission = Admission::None;
    FrameReason reasons = FrameReason::None;
    if (any(input.immediate_reasons)) {
      // Clock restarts: banked elapsed would admit a second frame.
      admission = Admission::Immediate;
      reasons = input.immediate_reasons;
    } else if (const auto regular = regular_period(input);
               regular && elapsed_ >= regular->period - 1e-12) {
      admission = regular->admission;
      reasons = regular->reasons;
    }
    if (admission == Admission::None) {
      stats_.skipped++;
      return {};
    }
    stats_.admitted++;
    const double dt = elapsed_;
    elapsed_ = 0.0;
    return {true, dt, admission, reasons};
  }

  Mode mode_ = Mode::Continuous;
  int target_fps_ = 0;
  double elapsed_ = 0.0;
  double now_ = 0.0;
  bool anchored_ = false;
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

template <typename FrameFn>
inline CadenceStats
drive_headless_admission(CadenceDriver &driver,
                         std::span<const double> callback_dts,
                         std::span<const AdmissionInput> inputs,
                         FrameFn &&frame) {
  for (size_t i = 0; i < callback_dts.size(); i++) {
    const auto decision = driver.on_callback(
        callback_dts[i], i < inputs.size() ? inputs[i] : AdmissionInput{});
    if (decision.admitted)
      frame(decision);
  }
  return driver.cadence_stats();
}

} // namespace afterhours::frame_loop
