// E2E Testing Framework - Pending Command Component
// ECS component for command dispatch
#pragma once

#include "../key_codes.h"

#include "../../ecs.h"

#include <chrono>
#include <cmath>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace afterhours {
namespace testing {

namespace detail {

// Parse string to type T using appropriate method
template <typename T> T parse_string(const std::string &s) {
  if constexpr (std::is_same_v<T, std::string>)
    return s;
  else if constexpr (std::is_same_v<T, int>)
    return std::stoi(s);
  else if constexpr (std::is_same_v<T, long>)
    return std::stol(s);
  else if constexpr (std::is_same_v<T, float>)
    return std::stof(s);
  else if constexpr (std::is_same_v<T, double>)
    return std::stod(s);
  else if constexpr (std::is_same_v<T, bool>) {
    if (s == "true" || s == "1" || s == "yes" || s == "on") return true;
    if (s == "false" || s == "0" || s == "no" || s == "off") return false;
    throw std::invalid_argument("not a bool: " + s);
  }
  else
    static_assert(sizeof(T) == 0, "No built-in parser for T");
}

// Whole-token numbers for script assertions, where a prefix parse would
// turn a typo into a plausible value. Non-finite floats don't count.
inline std::optional<float> parse_strict_float(const std::string &text) {
  try {
    std::size_t used = 0;
    const float value = std::stof(text, &used);
    if (used != text.size() || !std::isfinite(value)) return std::nullopt;
    return value;
  } catch (...) {
    return std::nullopt;
  }
}

// Durations keep the trailing `s` the timeout header already accepts
// (and the old prefix parses honoured), so `wait 2s` still means two.
inline std::optional<float> parse_seconds(const std::string &text) {
  if (!text.empty() && (text.back() == 's' || text.back() == 'S'))
    return parse_strict_float(text.substr(0, text.size() - 1));
  return parse_strict_float(text);
}

inline std::optional<int> parse_strict_int(const std::string &text) {
  try {
    std::size_t used = 0;
    const int value = std::stoi(text, &used);
    if (used != text.size()) return std::nullopt;
    return value;
  } catch (...) {
    return std::nullopt;
  }
}

inline std::chrono::steady_clock::time_point wall_deadline_after(float seconds) {
  return std::chrono::steady_clock::now() +
         std::chrono::duration_cast<std::chrono::steady_clock::duration>(
             std::chrono::duration<float>(seconds));
}

} // namespace detail

// Command processing state
enum class CommandState {
  Ready,    // Ready to be processed by handlers
  Retry,    // A check handler recognized it but needs to retry next frame
  Running,  // A handler started a side effect and still owns the command
  Consumed, // Fully processed (success, failure, or cancellation)
};

// Component for ALL command dispatch (built-in and custom)
// Systems check is_consumed() and call consume() or fail() when handling
//
// Keep this minimal - just command name and string args.
// Handlers parse what they need from args using the helper methods.
// This supports any custom command without changing the component.
struct PendingE2ECommand : BaseComponent {
  std::string name; // Command name (e.g., "type", "click", "my_custom_cmd")
  std::vector<std::string> args;
  int line_number = 0;
  std::string error_message;
  // Latest mismatch from retry_with(); reported if the command times out.
  // reset_retry() keeps it: it is the most recent evaluation, not a frame's.
  std::string last_mismatch;
  int frames_alive = 0; // How many frames this command has existed
  long long seen_render = -1;
  static constexpr int MAX_FRAMES = 30; // Commands timeout after 30 frames (~0.5s at 60fps)
  CommandState state = CommandState::Ready;
  // `wait_until SECONDS cmd ...`: a failure or stall is rearmed and retried
  // until this many seconds run out. 0 = an ordinary command.
  float wait_until_seconds = 0.f;
  float retry_budget = 0.f;
  std::optional<std::chrono::steady_clock::time_point> wall_deadline;
  // Some handler called retry() or retry_with(), so the command is known
  // here. A timeout without it means nothing on this SystemManager handled it.
  bool recognised = false;
  // The running budget the handler asked for in start_running(), and how
  // much of it cleanup has handed back in dt. A timeout of 0 leaves the
  // script timeout as the only bound.
  float running_timeout_seconds = 0.f;
  float running_elapsed_seconds = 0.f;
  // Latest report_progress(). Command and script timeouts quote it, because
  // "walk_to timed out" doesn't say where the walker got stuck.
  std::string last_progress;

  // Increment frame counter, returns true if timed out
  bool tick_frame() {
    frames_alive++;
    return frames_alive > MAX_FRAMES;
  }

  // Check if this is a wait command (exempt from timeout)
  bool is_wait_command() const {
    return name == "wait" || name == "wait_frames" || name == "wait_wall" ||
           name == "wait_resized" || name == "resize_steps";
  }

  // Check if this is a specific command
  bool is(const std::string &cmd_name) const { return name == cmd_name; }

  // Mark command as successfully processed. A running command releases its
  // input here, so handlers don't repeat that at every exit.
  void consume() {
    state = CommandState::Consumed;
    release_running_input();
  }

  // Start a command with side effects that takes more than a frame, such as
  // walking somewhere while a key is held. Returns true only on the frame it
  // starts, so the handler can press the key once and then just steer:
  //
  //   if (cmd.start_running(10.f, [] { set_key_up(keys::W); }))
  //     set_key_down(keys::W);
  //   cmd.report_progress(...);
  //   if (arrived) cmd.consume();
  //
  // Running replaces the 30-frame check timeout with timeout_seconds of
  // cleanup dt (0 means only the script timeout bounds it). frames_alive
  // keeps counting, the unknown handler leaves the command alone, and the
  // runner already holds dispatch while it pends. The framework calls
  // release exactly once, on consume(), fail(), the running timeout, or
  // cancellation. Later calls return false and keep the first timeout and
  // release, and a consumed command never restarts.
  bool start_running(float timeout_seconds,
                     std::function<void()> release = {}) {
    if (started_running || state == CommandState::Consumed) return false;
    state = CommandState::Running;
    recognised = true;
    started_running = true;
    running_timeout_seconds = timeout_seconds > 0.f ? timeout_seconds : 0.f;
    release_fn = std::move(release);
    return true;
  }

  bool is_running() const { return state == CommandState::Running; }

  // True once start_running() has succeeded, including after the command
  // ends. wait_until uses it to leave side effects alone.
  bool has_started_running() const { return started_running; }

  // Say where a running command has got to. The runner exposes the latest
  // message and both timeouts quote it.
  void report_progress(std::string message) {
    if (!is_consumed()) last_progress = std::move(message);
  }

  // Charge cleanup dt to a running command, returning true when its budget
  // runs out. Handlers run before cleanup, so finishing on the deadline
  // frame still counts as finishing in time.
  bool tick_running(float dt) {
    frames_alive++;
    if (dt > 0.f) running_elapsed_seconds += dt;
    return running_timeout_seconds > 0.f &&
           running_elapsed_seconds >= running_timeout_seconds;
  }

  // End an unconsumed command without failing it, releasing running input.
  // The runner cancels on script timeout, skip, and reset, and whoever did
  // that owns the script's result, so cleanup won't charge a second error.
  void cancel(const std::string &reason = {}) {
    if (is_consumed()) return;
    state = CommandState::Consumed;
    cancelled = true;
    error_message = reason;
    release_running_input();
  }

  bool was_cancelled() const { return cancelled; }

  // Mark command to retry next frame (recognized but waiting for condition).
  // A running command stays running, since demoting it would hand it back
  // to the 30-frame check timeout.
  void retry() {
    recognised = true;
    if (is_running()) return;
    state = CommandState::Retry;
  }

  // Retry with the mismatch to report if the command still hasn't passed
  // when the cleanup timeout fires. This is the retrying-assert helper:
  // a handler checks its condition each frame and calls this instead of
  // fail() when the value is wrong, so a state that lands one frame after
  // the assertion runs passes instead of failing on first evaluation.
  // Malformed assertions still fail() immediately; they can never pass.
  void retry_with(const std::string &mismatch) {
    recognised = true;
    last_mismatch = mismatch;
    if (is_running()) return;
    state = CommandState::Retry;
  }

  // Undo a failure so handlers evaluate the command again next frame. Used
  // by wait_until; only safe for checks, so a command that started running
  // keeps whatever result it reached.
  void rearm() {
    if (started_running) return;
    if (!success) last_mismatch = error_message;
    state = CommandState::Ready;
    success = true;
    error_message.clear();
    frames_alive = 0;
  }

  void expect(bool ok, const std::string &mismatch) {
    if (ok)
      consume();
    else
      retry_with(mismatch);
  }

  // Check if already handled by a previous system
  bool is_consumed() const { return state == CommandState::Consumed; }

  // Check if command is waiting to retry
  bool is_retry() const { return state == CommandState::Retry; }

  // Reset retry state for next frame
  void reset_retry() {
    if (state == CommandState::Retry)
      state = CommandState::Ready;
  }

  // Mark command as failed with error message, releasing running input.
  void fail(const std::string &msg) {
    state = CommandState::Consumed;
    success = false;
    cancelled = false;
    error_message = msg;
    release_running_input();
  }

  // Check if command succeeded (only valid after consumed)
  bool succeeded() const { return success; }

  // Check if command has at least n args
  bool has_args(size_t n) const { return args.size() >= n; }

  // Get raw arg string, or empty if missing
  const std::string &arg(size_t idx) const {
    static const std::string empty;
    return idx < args.size() ? args[idx] : empty;
  }

  // TODO should this be allowed to throw an exception? or auto fail() ?
  // Get arg as type T, or default if missing/invalid
  // Usage: cmd.arg_as<int>(0), cmd.arg_as<float>(1, 0.5f)
  template <typename T> T arg_as(size_t idx, T def = T{}) const {
    if (idx >= args.size())
      return def;
    try {
      return detail::parse_string<T>(args[idx]);
    } catch (...) {
      return def;
    }
  }

  // Get arg as type T with custom parser
  template <typename T, typename Parser>
  T arg_as(size_t idx, T def, Parser parser) const {
    if (idx >= args.size())
      return def;
    try {
      return parser(args[idx]);
    } catch (...) {
      return def;
    }
  }

  // Get arg as optional<T>, nullopt if missing or parse fails
  template <typename T> std::optional<T> maybe_arg_as(size_t idx) const {
    if (idx >= args.size())
      return std::nullopt;
    try {
      return detail::parse_string<T>(args[idx]);
    } catch (...) {
      return std::nullopt;
    }
  }

  // Get arg as optional<T> with custom parser
  template <typename T, typename Parser>
  std::optional<T> maybe_arg_as(size_t idx, Parser parser) const {
    if (idx >= args.size())
      return std::nullopt;
    try {
      return parser(args[idx]);
    } catch (...) {
      return std::nullopt;
    }
  }

  // Get a coordinate arg as pixels. If the raw string ends with '%', it is
  // interpreted as a screen percentage and converted using screen_dim (the
  // screen width or height depending on the axis).
  // Usage: cmd.coord_arg(0, screen_w)  // x-axis
  //        cmd.coord_arg(1, screen_h)  // y-axis
  float coord_arg(size_t idx, float screen_dim) const {
    if (idx >= args.size())
      return 0.f;
    const std::string &s = args[idx];
    if (!s.empty() && s.back() == '%') {
      float pct = std::stof(s.substr(0, s.size() - 1));
      return (pct / 100.0f) * screen_dim;
    }
    return std::stof(s);
  }

private:
  // The callback moves out before it runs, so a release that ends the
  // command again, or a second terminal call, can't run it twice.
  void release_running_input() {
    auto release = std::move(release_fn);
    release_fn = nullptr;
    if (release) release();
  }

  bool success = true;
  bool started_running = false;
  bool cancelled = false;
  std::function<void()> release_fn;
};

} // namespace testing
} // namespace afterhours
