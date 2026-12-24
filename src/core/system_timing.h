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

// Separates a render cost from an update cost with the same name. It lives
// here rather than in system.h so the graphics present path can open a
// timing scope without including the ECS.
enum struct SystemPhase { Update, FixedUpdate, Render };
} // namespace afterhours

#if AFTERHOURS_ENABLE_PROFILING
#include <array>
#include <chrono>
#include <cstdint>
#include <string_view>

namespace afterhours {
namespace profiling::detail {
using Clock = std::chrono::steady_clock;
// Present is split from ordinary scopes because a swap wait is not work
// the game did, and a frame that is mostly swap wants a different fix.
enum struct TimingKind { Scope, Present };
using Callback = void (*)(void *, std::string_view, SystemPhase, double, int,
                          TimingKind, int);
struct Observer {
    std::uint64_t token = 0;
    void *context = nullptr;
    Callback callback = nullptr;
};
inline thread_local std::array<Observer, 8> observers{};
inline thread_local std::uint64_t next_token = 1;
inline thread_local std::size_t observer_count = 0;
// Open timing scopes on this thread. Only depth 0 accounts for frame time:
// a zone inside a system is already inside the system's milliseconds, and
// summing the snapshot's systems would count it twice.
inline thread_local int scope_depth = 0;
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
    TimingKind kind = TimingKind::Scope;
    int depth = 0;
    bool active = false;
    TimingScope(std::string_view label, SystemPhase p,
                TimingKind k = TimingKind::Scope)
        : name(label), phase(p), kind(k) {
        if (!observer_count) return;
        for (std::size_t i = 0; i < observers.size(); ++i) {
            tokens[i] = observers[i].token;
            active |= tokens[i] != 0;
        }
        if (!active) return;
        depth = scope_depth++;
        start = Clock::now();
    }
    ~TimingScope() {
        if (!active) return;
        const double elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        --scope_depth;
        for (std::size_t i = 0; i < observers.size(); ++i) {
            const auto observer = observers[i];
            if (!tokens[i] || observer.token != tokens[i]) continue;
            observer.callback(observer.context, name, phase, elapsed,
                              entity_count, kind, depth);
        }
    }
    TimingScope(const TimingScope &) = delete;
    TimingScope &operator=(const TimingScope &) = delete;
};
}
}
#endif
