#pragma once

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

using BackendSeedFn = void (*)(unsigned int);
inline BackendSeedFn backend_seed = nullptr;

}  // namespace detail

// Opt-in: get_time() changes only after enable().
struct Clock {
    bool frozen = false;
    double elapsed = 0.0;
    uint64_t tick_count = 0;
    double time_scale = 1.0;
    std::optional<uint64_t> seed_value;

    float sim_dt(float dt) const {
        if (frozen || dt <= 0.f) return 0.f;
        return static_cast<float>(static_cast<double>(dt) *
                                  std::max(0.0, time_scale));
    }

    // Pass raw dt; scaling here would land twice if pre-scaled.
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

    void set_seed(uint64_t seed) { seed_value = seed; }
    void clear_seed() { seed_value.reset(); }
    bool has_seed() const { return seed_value.has_value(); }
    uint64_t seed() const { return seed_value.value_or(0); }

    std::optional<uint64_t> try_seed_for(uint64_t salt) const {
        if (!seed_value) return std::nullopt;
        return detail::splitmix64(*seed_value ^ salt);
    }
    std::optional<uint64_t> try_seed_for(std::string_view label) const {
        return try_seed_for(detail::hash_label(label));
    }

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
inline bool enabled = false;
}  // namespace detail

inline Clock &enable() {
    detail::enabled = true;
    return global();
}
inline void disable() { detail::enabled = false; }
inline bool enabled() { return detail::enabled; }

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
