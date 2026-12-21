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
#include <utility>

namespace afterhours::frame_loop {

// The frame scheduler both windowed backends run.
//
// A host used to have one bool and one mode: either every callback was a
// candidate at the target rate, or nothing ran without a request. That cannot
// say the thing a desktop app actually means -- input and a worker completion
// draw now, timers tick a few times a second, something moving gets the
// display rate until it stops, and the rest of the time nothing runs at all --
// so consumers kept their own policy in front of a continuous callback.
//
// The model here is three cadence classes over one base:
//
//   Immediate   one frame at the next callback, whatever the cap says.
//               Input edges, window events, async completions, an explicit
//               request_frame(). Coalesced: ten requests are one frame, with
//               every reason still on it.
//   Periodic    a standing demand with an interval, for timers that have no
//               exact deadline to publish.
//   Continuous  a standing demand for every regular frame while it lasts,
//               for motion. Clear it when the motion ends.
//
// Mode is only the base under those: Continuous adds a continuous demand of
// its own, OnDemand adds nothing. target_fps is the ceiling on *regular*
// frames in both modes, so an on-demand app that wants 60 fps animation and a
// 2 fps idle pulse says target_fps = 60, a periodic demand at 0.5s, and a
// continuous demand while something moves -- rather than capping itself at
// 10 and then finding its animation capped too. An immediate request is the
// one thing that lands early, and it lands once.
//
// Standing demands are keyed so a system can replace or withdraw its own
// without knowing anyone else's. Everything in this header is thread-safe
// except CadenceDriver, which belongs to the host loop.

enum class Mode { Continuous, OnDemand };

// Why a frame was asked for. A bitmask, because requests coalesce and a host
// logging its wakeups wants all of them, not whichever arrived last.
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

// What admitted a frame. Base is Mode::Continuous with nobody asking for
// anything, kept apart from Continuous so an idle-cost log can tell a host
// that is simply running from one an animation is holding open.
enum class Admission { None, Immediate, Periodic, Continuous, Base, Deadline };

struct CadenceDemand {
  CadenceClass cadence = CadenceClass::Continuous;
  double interval_seconds = 0.0; // Periodic only
  FrameReason reason = FrameReason::Explicit;
};

// One callback's worth of asking, reduced from the global requests and
// demands plus whatever the backend knows locally (a held key, say). Pure
// data, so CadenceDriver can be driven headlessly with scripted inputs.
struct AdmissionInput {
  FrameReason immediate_reasons = FrameReason::None;
  bool continuous = false;
  FrameReason continuous_reasons = FrameReason::None;
  // The shortest periodic interval anyone asked for; 0 is none.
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
  // The earliest deadline anyone declared, on now_seconds()'s clock, and
  // the reasons of the deadlines that share it.
  std::optional<double> next_deadline;
  FrameReason deadline_reasons = FrameReason::None;

  void add_deadline(double at, FrameReason reason) {
    if (!next_deadline || at < *next_deadline) {
      next_deadline = at;
      deadline_reasons = reason;
    } else if (at == *next_deadline) {
      deadline_reasons |= reason;
    }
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

// Monotonic seconds on the scheduler's clock. Backends stamp callbacks with
// it and anything publishing a time reads it, so the two cannot drift apart
// the way a display-link duration and a wall clock do.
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
  // Declared by systems and widgets during a frame, cleared when the next
  // one is admitted. Frame-scoped on purpose: a widget that stopped being
  // built has nothing to withdraw, and a standing continuous demand from a
  // spinner nobody draws any more is an app that never idles again.
  std::map<std::string, CadenceDemand> frame_demands;
  std::map<std::string, std::pair<double, FrameReason>> deadlines;
  bool frame_in_progress = false;
  // Bumped on every request, demand change and mode change, so a host
  // sleeping until its next scheduled frame can tell that the schedule it
  // went to sleep on is no longer the schedule.
  uint64_t generation = 0;
  std::function<void()> wake_handler;
  Stats stats;
  CadenceDecision last_decision;
};
inline State &state() {
  static State s;
  return s;
}

// Called with the mutex released. The condition variable wakes a host that
// sleeps in its own loop (raylib); the handler wakes one whose callbacks come
// from the platform (a paused MTKView has to be told to draw, and only the
// backend knows how).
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
  for (const auto &[key, demand] : s.frame_demands) {
    (void)key;
    input.add_demand(demand);
  }
  for (const auto &[key, deadline] : s.deadlines) {
    (void)key;
    input.add_deadline(deadline.first, deadline.second);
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

// The backend's "a callback is needed now" hook. One host, one handler; a
// later run() replaces it. It may be called from any thread that requests a
// frame, so it must do its own hop to the UI thread.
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

// Ask for one frame at the next callback, in every mode. This is the wake
// token a future, a stream sink, a file watcher or a native notification
// calls when its result is ready to be drawn; it never touches ECS state, so
// it is safe from a worker thread. Jobs finishing in jobs::Pool already call
// it.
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

// Standing demands. Immediate is refused here rather than stored: a standing
// "now" is a request_frame() that forgot to happen, and storing it would
// admit every callback forever.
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
  // Withdrawing the last demand is what lets a paused display link stay
  // paused, so the host has to hear about it as much as about a new one.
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

// Frame declarations: what a system or widget says about itself while it
// runs. A caret knows when it blinks, a tween knows it is moving until it
// lands, a toast knows when it expires, and none of them had anywhere to say
// so -- so a host gave all timed work a conservative periodic cadence, or
// enumerated the animated things by hand and missed the backdrop.
//
// They last until the next admitted frame, which clears them before it runs
// and collects whatever that frame declares. Publish from the system or
// widget that owns the state, every frame it is true; a declaration made once
// from a worker and never repeated is a standing demand or a request, not
// this. Outside a frame a declaration wakes the host, because a paused
// display link with nothing booked would not produce the callback that reads
// it; inside one it does not, because the backend schedules on its way out.
namespace detail {
inline void declared() {
  bool in_frame = false;
  {
    std::lock_guard lock(state().mutex);
    in_frame = state().frame_in_progress;
  }
  if (!in_frame)
    notify_wake();
}
} // namespace detail

inline bool declare_next_frame_at(std::string_view key, double at_seconds,
                                  FrameReason reason = FrameReason::Timer) {
  if (key.empty() || at_seconds != at_seconds)
    return false;
  auto &s = detail::state();
  {
    std::lock_guard lock(s.mutex);
    s.deadlines[std::string(key)] = {
        at_seconds, any(reason) ? reason : FrameReason::Timer};
    s.generation++;
  }
  detail::declared();
  return true;
}

inline bool declare_next_frame_in(std::string_view key, double delay_seconds,
                                  FrameReason reason = FrameReason::Timer) {
  if (!(delay_seconds >= 0.0))
    return false;
  return declare_next_frame_at(key, now_seconds() + delay_seconds, reason);
}

// Continuous until the frame that stops declaring it, which is how an
// animation says "until my terminal frame" without knowing when that is.
inline bool declare_continuous(
    std::string_view key, FrameReason reason = FrameReason::Animation) {
  if (key.empty())
    return false;
  auto &s = detail::state();
  {
    std::lock_guard lock(s.mutex);
    s.frame_demands[std::string(key)] = {CadenceClass::Continuous, 0.0,
                                         any(reason) ? reason
                                                     : FrameReason::Animation};
    s.generation++;
  }
  detail::declared();
  return true;
}

inline bool declare_periodic(std::string_view key, double interval_seconds,
                             FrameReason reason = FrameReason::Timer) {
  if (key.empty() || !(interval_seconds > 0.0))
    return false;
  auto &s = detail::state();
  {
    std::lock_guard lock(s.mutex);
    s.frame_demands[std::string(key)] = {CadenceClass::Periodic,
                                         interval_seconds,
                                         any(reason) ? reason
                                                     : FrameReason::Timer};
    s.generation++;
  }
  detail::declared();
  return true;
}

inline std::map<std::string, std::pair<double, FrameReason>> frame_deadlines() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.deadlines;
}

inline void clear_frame_declarations() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.frame_demands.clear();
  s.deadlines.clear();
}

// The backend's half of the bargain, and a host with its own loop owes the
// same two calls around a frame it admitted.
inline void begin_admitted_frame() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.frame_demands.clear();
  s.deadlines.clear();
  s.frame_in_progress = true;
}

inline void end_admitted_frame() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.frame_in_progress = false;
}

// What is being asked for right now, without consuming any of it.
inline AdmissionInput admission_input() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return detail::input_locked(s);
}

// The same, with the immediate requests consumed. A host takes this at a
// callback: an immediate request always admits, so there is no callback that
// consumes one and then declines to run it.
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

// Sleep until the schedule changes or the timeout runs out. True when it
// changed, which is the host's cue to work out its next frame again rather
// than trust the one it went to sleep on.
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

// A backend records each callback here. The admitted decision is kept so a
// frame can ask why it is running and how long it has actually been, which a
// backend frame timer cannot answer after an idle stretch: raylib's still
// holds the duration of the frame before the stretch.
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

// Counters and the pending request only. Standing demands belong to whoever
// set them and a test resetting counters must not withdraw an app's timers.
inline void reset_stats() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.stats = {};
  s.pending = FrameReason::None;
}

// Pure admission decision from the backend callback, driven headlessly.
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

  // The host's live mode and cap, which a frame may have changed. Scheduling
  // the next frame has to read them as they are now, not as the callback that
  // just ran found them.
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

  // The same decision stamped with an absolute time from now_seconds(), which
  // is what a backend with a real clock has. The first stamp anchors the
  // driver and credits no elapsed time: a process that took five seconds to
  // open its window has not been idle for five seconds.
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

  // How long the host may sleep before the next frame is due, or nothing when
  // no frame is scheduled at all and only a request can produce one. This is
  // the number a paused display link and a sleeping loop both need, and the
  // reason admission is a pure driver rather than a check inside a callback.
  [[nodiscard]] std::optional<double>
  seconds_until_next_frame(const AdmissionInput &input) const {
    if (any(input.immediate_reasons))
      return 0.0;
    std::optional<double> next;
    if (const auto regular = regular_period(input)) {
      const double left = regular->period - elapsed_;
      next = left > 0.0 ? left : 0.0;
    }
    if (input.next_deadline) {
      const double left = *input.next_deadline - now_;
      const double due = left > 0.0 ? left : 0.0;
      if (!next || due < *next)
        next = due;
    }
    return next;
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

  // The fastest regular cadence anyone wants, held to the cap. Continuous
  // wants every callback, so the cap is the whole answer there; a periodic
  // demand faster than the cap gets the cap, and one slower keeps its own
  // interval rather than being rounded up to a frame rate.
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
      // Early, once, and the regular clock restarts from the frame that ran:
      // leaving the elapsed time banked would admit a second frame at the
      // next callback for no reason anyone asked for.
      admission = Admission::Immediate;
      reasons = input.immediate_reasons;
    } else if (input.next_deadline && now_ >= *input.next_deadline - 1e-12) {
      // Before the regular cadence, and past the cap: a deadline is a time
      // something visual changes, and a caret that blinks at the next cap
      // boundary instead is the uneven blink the periodic cadence gave.
      admission = Admission::Deadline;
      reasons = input.deadline_reasons;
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

// Typed injection, where the bool above could only say that something
// happened: a scripted run can hold an animation open for ten callbacks,
// drop a worker completion into a capped stretch, and count what ran.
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
