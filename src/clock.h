#pragma once

// App time in seconds; backend registers its clock, tests can hold it.

#include <chrono>
#include <optional>

namespace afterhours {
namespace clock {

using Source = double (*)();

namespace detail {
inline Source source = nullptr;
inline std::optional<double> manual;
} // namespace detail

// Called from backend registration, before main.
inline void set_source(Source fn) { detail::source = fn; }

inline double now() {
  if (detail::manual)
    return *detail::manual;
  if (detail::source)
    return detail::source();
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                       start)
      .count();
}

// Hold time still for tests/replays; clear to restore backend time.
inline void set_manual_time(double seconds) { detail::manual = seconds; }

inline void clear_manual_time() { detail::manual.reset(); }

} // namespace clock
} // namespace afterhours
