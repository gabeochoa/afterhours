#pragma once

#ifndef AFTERHOURS_ENABLE_PROFILING
#define AFTERHOURS_ENABLE_PROFILING 0
#endif

namespace afterhours {
namespace crash {
namespace detail {
// Which system is running. SystemManager sets it; crash reports read it.
inline const char *&running_system() {
  static const char *name = nullptr;
  return name;
}
} // namespace detail
inline void set_running_system(const char *name) {
  detail::running_system() = name;
}
inline const char *running_system() { return detail::running_system(); }
} // namespace crash
} // namespace afterhours

#if AFTERHOURS_ENABLE_PROFILING
#include <array>
#ifndef AFTER_HOURS_LITE_RUNTIME
#include <chrono>
#endif
#include <cstdint>
#include <string_view>

#include "../monotonic_clock.h"

namespace afterhours {
enum struct SystemPhase;
namespace profiling::detail {
#ifdef AFTER_HOURS_LITE_RUNTIME
// A count of monotonic nanoseconds. Ordinary builds keep steady_clock, so
// a test that moves a refreshed stamp an hour into the future still can.
struct Clock {
    using time_point = std::int64_t;
    static time_point now() { return steady_now_ns(); }
};
inline double milliseconds_between(Clock::time_point from, Clock::time_point to) {
    return static_cast<double>(to - from) / 1000000.0;
}
inline double seconds_between(Clock::time_point from, Clock::time_point to) {
    return static_cast<double>(to - from) / 1000000000.0;
}
#else
using Clock = std::chrono::steady_clock;
inline double milliseconds_between(Clock::time_point from, Clock::time_point to) {
    return std::chrono::duration<double, std::milli>(to - from).count();
}
inline double seconds_between(Clock::time_point from, Clock::time_point to) {
    return std::chrono::duration<double>(to - from).count();
}
#endif
using Callback = void (*)(void *, std::string_view, SystemPhase, double, int);
struct Observer {
    std::uint64_t token = 0;
    void *context = nullptr;
    Callback callback = nullptr;
};
inline thread_local std::array<Observer, 8> observers{};
inline thread_local std::uint64_t next_token = 1;
inline thread_local std::size_t observer_count = 0;
inline std::uint64_t subscribe(void *context, Callback callback) {
    for (auto &observer : observers) {
        if (observer.token) continue;
        observer = {next_token++, context, callback};
        ++observer_count;
        return observer.token;
    }
    return 0;
}
inline void unsubscribe(std::uint64_t token) {
    if (!token) return;
    for (auto &observer : observers) {
        if (observer.token != token) continue;
        observer = {};
        --observer_count;
        return;
    }
}
struct TimingScope {
    std::array<std::uint64_t, 8> tokens{};
    Clock::time_point start{};
    std::string_view name;
    SystemPhase phase;
    int entity_count = 0;
    bool active = false;
    TimingScope(std::string_view label, SystemPhase p) : name(label), phase(p) {
        if (!observer_count) return;
        for (std::size_t i = 0; i < observers.size(); ++i) {
            tokens[i] = observers[i].token;
            active |= tokens[i] != 0;
        }
        if (active) start = Clock::now();
    }
    ~TimingScope() {
        if (!active) return;
        const double elapsed = milliseconds_between(start, Clock::now());
        for (std::size_t i = 0; i < observers.size(); ++i) {
            const auto observer = observers[i];
            if (!tokens[i] || observer.token != tokens[i]) continue;
            observer.callback(observer.context, name, phase, elapsed, entity_count);
        }
    }
    TimingScope(const TimingScope &) = delete;
    TimingScope &operator=(const TimingScope &) = delete;
};
}
}
#endif
