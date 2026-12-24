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
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace afterhours {
enum struct SystemPhase;
namespace profiling::detail {
using Clock = std::chrono::steady_clock;
// One zone that was open when another opened. Copied rather than
// pointed at, because a heap scope can outlive the scope that enclosed
// it: RAII nesting is the convention, not a guarantee, and a profiler
// shouldn't be the thing that turns odd lifetime into a dangling read.
struct EnclosingZone {
    std::string name;
    SystemPhase phase;
};
// One finished scope. The whole enclosing chain rides along, outermost
// first, not just the immediate parent: the same leaf under two
// different grandparents is two rows, and a name alone merges them.
struct Sample {
    std::string_view name;
    SystemPhase phase{};
    double ms = 0;
    int entity_count = 0;
    std::string_view parent{};
    int depth = 0;
    const std::vector<EnclosingZone> *enclosing = nullptr;
};
using Callback = void (*)(void *, const Sample &);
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
    std::vector<EnclosingZone> enclosing;
    bool active = false;
    static std::vector<TimingScope *> &open() {
        static thread_local std::vector<TimingScope *> scopes;
        return scopes;
    }
    TimingScope(std::string_view label, SystemPhase p) : name(label), phase(p) {
        if (!observer_count) return;
        for (std::size_t i = 0; i < observers.size(); ++i) {
            tokens[i] = observers[i].token;
            active |= tokens[i] != 0;
        }
        if (!active) return;
        // Only when somebody is recording. A stopped collector leaves a
        // scope at one thread-local test, which is what lets zones stay
        // in a frame permanently.
        enclosing.reserve(open().size());
        for (TimingScope *scope : open())
            enclosing.push_back({std::string(scope->name), scope->phase});
        open().push_back(this);
        start = Clock::now();
    }
    ~TimingScope() {
        if (!active) return;
        const double elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        // Remove this scope wherever it sits. Popping the back assumes
        // scopes close in the order they opened, and an unbalanced heap
        // scope would leave a dead pointer on the stack for the next root
        // to adopt as its parent.
        auto &scopes = open();
        for (std::size_t i = scopes.size(); i > 0; --i) {
            if (scopes[i - 1] != this) continue;
            scopes.erase(scopes.begin() + static_cast<std::ptrdiff_t>(i - 1));
            break;
        }
        for (std::size_t i = 0; i < observers.size(); ++i) {
            const auto observer = observers[i];
            if (!tokens[i] || observer.token != tokens[i]) continue;
            observer.callback(observer.context,
                              Sample{name, phase, elapsed, entity_count,
                                     enclosing.empty() ? std::string_view{}
                                                       : std::string_view(enclosing.back().name),
                                     static_cast<int>(enclosing.size()),
                                     &enclosing});
        }
    }
    TimingScope(const TimingScope &) = delete;
    TimingScope &operator=(const TimingScope &) = delete;
};
}
}
#endif
