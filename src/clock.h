#pragma once

// What time the app thinks it is, in seconds.
//
// A text field wants this for one thing, telling a double click from two
// clicks, and it used to include graphics.h to ask. That kept text input
// off the none and PSX backends entirely, because graphics.h #errors
// there. The backend registers its own clock when it registers itself, so
// a windowed app reads exactly the time graphics::get_time() reports,
// simulated headless time included. With no backend the clock is the
// steady clock, and a test or a replay can hold it still.

#include <chrono>
#include <optional>

namespace afterhours {
namespace clock {

using Source = double (*)();

namespace detail {
inline Source &source() {
  static Source fn = nullptr;
  return fn;
}

inline std::optional<double> &manual() {
  static std::optional<double> seconds;
  return seconds;
}
} // namespace detail

// The backend's own clock. Called from backend registration, which runs
// before main in any TU that includes graphics.h.
inline void set_source(Source source) { detail::source() = source; }

inline double now() {
  if (detail::manual())
    return *detail::manual();
  if (detail::source())
    return detail::source()();
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                       start)
      .count();
}

// Hold the clock at one reading, for a test that needs a double click to
// be a double click on a loaded machine, or a replay with its own time.
// Clear it to hand time back to the backend.
inline void set_manual_time(double seconds) { detail::manual() = seconds; }

inline void clear_manual_time() { detail::manual().reset(); }

} // namespace clock
} // namespace afterhours
