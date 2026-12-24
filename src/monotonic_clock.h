#pragma once

// OS monotonic ns; Apple <chrono> drags format+streams.

#include <cstdint>

#ifdef _WIN32
// Declared, not windows.h (raylib collision).
union _LARGE_INTEGER;
extern "C" __declspec(dllimport) int __stdcall QueryPerformanceCounter(
    _LARGE_INTEGER *);
extern "C" __declspec(dllimport) int __stdcall QueryPerformanceFrequency(
    _LARGE_INTEGER *);
#else
#include <ctime>
#endif

namespace afterhours {

struct time_span {
  std::int64_t nanoseconds = 0;

  static constexpr time_span milliseconds(std::int64_t value) {
    return {value * 1000000};
  }

  static constexpr time_span seconds(std::int64_t value) {
    return {value * 1000000000};
  }

  static constexpr time_span minutes(std::int64_t value) {
    return seconds(value * 60);
  }
};

inline std::int64_t steady_now_ns() {
#ifdef _WIN32
  const auto ask = [](auto *function) {
    long long value = 0;
    function(reinterpret_cast<_LARGE_INTEGER *>(&value));
    return value;
  };
  static const long long frequency = [&] {
    const long long value = ask(QueryPerformanceFrequency);
    return value ? value : 1000000000;
  }();
  const long long count = ask(QueryPerformanceCounter);
  // Whole seconds first: count * 1e9 overflows a machine up for weeks.
  return count / frequency * 1000000000 +
         count % frequency * 1000000000 / frequency;
#else
  timespec now{};
  clock_gettime(CLOCK_MONOTONIC, &now);
  return static_cast<std::int64_t>(now.tv_sec) * 1000000000 + now.tv_nsec;
#endif
}

} // namespace afterhours
