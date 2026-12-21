#pragma once

#ifndef AFTERHOURS_ENABLE_PROFILING
#define AFTERHOURS_ENABLE_PROFILING 0
#endif

#include <optional>
#include <string_view>
#if defined(__APPLE__) || defined(__linux__)
#include <ctime>
#endif

namespace afterhours {
enum struct SystemPhase;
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

namespace profiling {

// Which clock a collector's numbers are in. Wall is what a person
// waits through, present and GPU included. Thread CPU is the CPU
// this thread was actually given, so being descheduled costs nothing
// and a neighbour's build cannot move the reading: Hanabi measured
// the same fixture at 4.5ms in its best wall bucket and 10.6ms at its
// median, and an A/B came out with the faster binary 50% slower, so
// no threshold built on wall zones can gate anything on a contended
// laptop. Neither replaces the other, and a snapshot says which one
// it is rather than leaving a gate to guess.
enum struct ClockKind { Wall, ThreadCpu };

// CPU this thread was actually given, so being descheduled costs
// nothing and a neighbour's build can't move the reading. Wall clock
// keeps the other meaning: what a person waits through. Here rather
// than beside the process metrics because the timing scope below is
// its other reader, and one clock with two spellings is two clocks
// the first time one of them is fixed.
inline std::optional<double> thread_cpu_seconds() {
#if defined(__APPLE__) || defined(__linux__)
    timespec ts{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return std::nullopt;
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) / 1e9;
#else
    return std::nullopt;
#endif
}

} // namespace profiling
} // namespace afterhours

#if AFTERHOURS_ENABLE_PROFILING
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <string_view>

namespace afterhours {
namespace profiling::detail {
using Clock = std::chrono::steady_clock;

// One finished scope, in the receiving collector's clock. `ms` is
// inclusive and `self_ms` has every scope opened inside it taken
// back out, because a flat name-and-phase table double counts a zone
// inside a system and then invites somebody to sum it.
struct Sample {
    std::string_view name;
    SystemPhase phase;
    double ms = 0;
    double self_ms = 0;
    std::string_view parent{};
    int depth = 0;
    int entity_count = 0;
};
using Callback = void (*)(void *, const Sample &);
struct Observer {
    std::uint64_t token = 0;
    void *context = nullptr;
    Callback callback = nullptr;
    ClockKind clock = ClockKind::Wall;
};
inline thread_local std::array<Observer, 8> observers{};
inline thread_local std::uint64_t next_token = 1;
inline thread_local std::size_t observer_count = 0;
inline std::uint64_t subscribe(void *context, Callback callback,
                               ClockKind clock = ClockKind::Wall) {
    for (auto &observer : observers) {
        if (observer.token) continue;
        observer = {next_token++, context, callback, clock};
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

// A system, or a zone inside one. Scopes nest the way C++ scopes do
// and are expected to: the parent is whoever was open, its children
// hand their time back to it, and a scope kept alive past its parent
// has no parent left to hand anything to.
//
// Only the clocks somebody subscribed for are read. With no
// collectors an open scope is one thread-local test, which is what
// lets the library place zones inside a frame and leave them there.
struct TimingScope {
    std::array<std::uint64_t, 8> tokens{};
    Clock::time_point wall_start{};
    std::optional<double> cpu_start;
    std::string_view name;
    SystemPhase phase;
    TimingScope *parent = nullptr;
    int depth = 0;
    int entity_count = 0;
    double child_wall_ms = 0;
    double child_cpu_ms = 0;
    bool need_wall = false;
    bool need_cpu = false;
    bool active = false;

    static TimingScope *&current() {
        static thread_local TimingScope *scope = nullptr;
        return scope;
    }

    // `inherit_phase` is for the library's own zones: text wrapping
    // is update work when layout calls it and render work when the
    // renderer does, and the call site cannot know which.
    TimingScope(std::string_view label, SystemPhase p,
                bool inherit_phase = false)
        : name(label), phase(p) {
        if (!observer_count) return;
        for (std::size_t i = 0; i < observers.size(); ++i) {
            tokens[i] = observers[i].token;
            if (!tokens[i]) continue;
            active = true;
            if (observers[i].clock == ClockKind::ThreadCpu)
                need_cpu = true;
            else
                need_wall = true;
        }
        if (!active) return;
        parent = current();
        if (parent) {
            depth = parent->depth + 1;
            if (inherit_phase) phase = parent->phase;
        }
        current() = this;
        if (need_wall) wall_start = Clock::now();
        if (need_cpu) cpu_start = thread_cpu_seconds();
    }
    ~TimingScope() {
        if (!active) return;
        const double wall_ms =
            need_wall ? std::chrono::duration<double, std::milli>(
                            Clock::now() - wall_start)
                            .count()
                      : 0;
        double cpu_ms = 0;
        if (need_cpu && cpu_start) {
            if (const auto now = thread_cpu_seconds())
                cpu_ms = std::max(0., (*now - *cpu_start) * 1000.);
        }
        if (current() == this) current() = parent;
        if (parent) {
            parent->child_wall_ms += wall_ms;
            parent->child_cpu_ms += cpu_ms;
        }
        for (std::size_t i = 0; i < observers.size(); ++i) {
            const auto observer = observers[i];
            if (!tokens[i] || observer.token != tokens[i]) continue;
            const bool cpu = observer.clock == ClockKind::ThreadCpu;
            const double ms = cpu ? cpu_ms : wall_ms;
            observer.callback(
                observer.context,
                Sample{name, phase, ms,
                       std::max(0., ms - (cpu ? child_cpu_ms : child_wall_ms)),
                       parent ? parent->name : std::string_view{}, depth,
                       entity_count});
        }
    }
    TimingScope(const TimingScope &) = delete;
    TimingScope &operator=(const TimingScope &) = delete;
};
}
}
#endif

namespace afterhours::profiling {
// A zone whose end is not a brace, for the renderers: command build
// hands variables to draw, so the two cannot each be a block without
// restructuring both around the profiler. finish() is the end;
// destruction without it ends it too.
class ZoneScope {
 public:
  ZoneScope(std::string_view name, SystemPhase phase)
#if AFTERHOURS_ENABLE_PROFILING
      : scope_(std::in_place, name, phase)
#endif
  {
#if !AFTERHOURS_ENABLE_PROFILING
    (void)name;
    (void)phase;
#endif
  }
  void finish() {
#if AFTERHOURS_ENABLE_PROFILING
    scope_.reset();
#endif
  }
  ZoneScope(const ZoneScope &) = delete;
  ZoneScope &operator=(const ZoneScope &) = delete;

 private:
#if AFTERHOURS_ENABLE_PROFILING
  std::optional<detail::TimingScope> scope_;
#endif
};
} // namespace afterhours::profiling

// Here rather than in profiling.h so the library can place its own
// zones without every UI header including the collector. The phase
// is inherited from whoever is open; a zone opened outside a system
// is update work.
#if AFTERHOURS_ENABLE_PROFILING
#define AFTERHOURS_PROFILE_ZONE(name) \
    const auto afterhours_zone_##__LINE__ = \
        ::afterhours::profiling::detail::TimingScope{ \
            name, ::afterhours::SystemPhase::Update, true}
#else
#define AFTERHOURS_PROFILE_ZONE(name) do {} while (false)
#endif
