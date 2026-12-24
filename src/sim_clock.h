#pragma once

// The deterministic clock's state, kept light and below everything that
// reads it. src/plugins/deterministic_clock.h is the door games include;
// it adds the one set_seed that also seeds RandomEngine and the backend.
// This header exists so core/system.h, graphics.h, and the e2e runner
// can all consult the same clock without core including a plugin or the
// random engine.
//
// Nothing here arms itself. A clock only drives graphics::get_time()
// after deterministic_clock::enable(), and it only advances when a fixed
// step or an explicit advance() moves it, so a normal windowed game that
// happens to link this header keeps real time.

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>

namespace afterhours {
namespace deterministic_clock {

namespace detail {

inline uint64_t splitmix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

inline uint64_t hash_label(std::string_view label) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : label) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

// graphics.h installs the backend's set_random_seed here, because the
// plugin header can't see a backend and this header must not try. A
// program that never includes graphics.h has no backend RNG to seed.
using BackendSeedFn = void (*)(unsigned int);
inline BackendSeedFn &backend_seed_fn() {
    static BackendSeedFn fn = nullptr;
    return fn;
}

}  // namespace detail

// One simulation's clock, as a value. Give each world its own and they
// can run side by side or in parallel; the global clock below is just
// the one graphics::get_time() can be pointed at.
//
// advance() is the only thing that moves it, and a fixed step calls it
// exactly once, which is the whole point: game code doesn't get to
// advance a clock a second system will advance again. The tick count
// rises with every advance, frozen ones included, because a step that
// ran with dt 0 still ran.
struct Clock {
    bool frozen = false;
    double elapsed = 0.0;
    uint64_t tick_count = 0;
    double time_scale = 1.0;
    std::optional<uint64_t> seed_value;

    // What a raw dt is worth in simulation time: nothing while frozen,
    // scaled otherwise. Reading this doesn't move the clock.
    float sim_dt(float dt) const {
        if (frozen || dt <= 0.f) return 0.f;
        return static_cast<float>(static_cast<double>(dt) *
                                  std::max(0.0, time_scale));
    }

    // Move by a raw dt and answer the simulation dt that was applied,
    // which is the one systems should run with. Callers who used to
    // write advance(sim_dt(dt)) should now pass dt alone, or a time
    // scale would land twice.
    float advance(float dt) {
        const float scaled = sim_dt(dt);
        elapsed += static_cast<double>(scaled);
        ++tick_count;
        return scaled;
    }

    void reset(double start = 0.0) {
        elapsed = start;
        tick_count = 0;
    }

    double seconds() const { return elapsed; }
    uint64_t ticks() const { return tick_count; }

    void set_time_scale(double scale) { time_scale = std::max(0.0, scale); }

    // Recording a seed here doesn't touch any global RNG: a world that
    // owns a clock usually owns its streams too, and it can seed them
    // from seed_for(). The global deterministic_clock::set_seed is the
    // one that reaches RandomEngine and the backend as well.
    void set_seed(uint64_t seed) { seed_value = seed; }
    void clear_seed() { seed_value.reset(); }
    bool has_seed() const { return seed_value.has_value(); }
    uint64_t seed() const { return seed_value.value_or(0); }

    // No seed is a real answer here, distinct from seeding with any value.
    std::optional<uint64_t> try_seed_for(uint64_t salt) const {
        if (!seed_value) return std::nullopt;
        return detail::splitmix64(*seed_value ^ salt);
    }
    std::optional<uint64_t> try_seed_for(std::string_view label) const {
        return try_seed_for(detail::hash_label(label));
    }

    // Convenience form for callers that always want a stream; it falls
    // back to a documented base when nothing was seeded.
    uint64_t seed_for(uint64_t salt) const {
        return try_seed_for(salt).value_or(
            detail::splitmix64(1337ULL ^ salt));
    }
    uint64_t seed_for(std::string_view label) const {
        return seed_for(detail::hash_label(label));
    }
};

inline Clock &global() {
    static Clock clock;
    return clock;
}

namespace detail {
inline bool &enabled_slot() {
    static bool enabled = false;
    return enabled;
}
}  // namespace detail

// Point graphics::get_time() at the global clock. Until this runs, the
// clock is bookkeeping and get_time() keeps the backend's answer, so
// seeding or resetting one can't make a windowed game deterministic by
// accident. enable() doesn't reset anything; a run that wants a clean
// start calls reset() too.
inline Clock &enable() {
    detail::enabled_slot() = true;
    return global();
}
inline void disable() { detail::enabled_slot() = false; }
inline bool enabled() { return detail::enabled_slot(); }

inline void set_frozen(bool frozen) { global().frozen = frozen; }
inline bool is_frozen() { return global().frozen; }

inline void clear_seed() { global().clear_seed(); }
inline bool has_seed() { return global().has_seed(); }
inline uint64_t seed() { return global().seed(); }

inline void reset(double elapsed = 0.0) { global().reset(elapsed); }
inline float sim_dt(float dt) { return global().sim_dt(dt); }
inline float advance(float dt) { return global().advance(dt); }
inline double seconds() { return global().seconds(); }
inline uint64_t ticks() { return global().ticks(); }
inline void set_time_scale(double scale) { global().set_time_scale(scale); }
inline double time_scale() { return global().time_scale; }

inline std::optional<uint64_t> try_seed_for(uint64_t salt) {
    return global().try_seed_for(salt);
}
inline std::optional<uint64_t> try_seed_for(std::string_view label) {
    return global().try_seed_for(label);
}
inline uint64_t seed_for(uint64_t salt) { return global().seed_for(salt); }
inline uint64_t seed_for(std::string_view label) {
    return global().seed_for(label);
}

}  // namespace deterministic_clock
}  // namespace afterhours
