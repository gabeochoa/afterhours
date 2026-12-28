#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace afterhours {
namespace deterministic_clock {

namespace detail {

inline bool& frozen_slot() {
    static bool frozen = false;
    return frozen;
}

inline uint64_t& seed_slot() {
    static uint64_t seed = 0;
    return seed;
}

inline bool& has_seed_slot() {
    static bool has_seed = false;
    return has_seed;
}

inline double& elapsed_slot() {
    static double elapsed = 0.0;
    return elapsed;
}

inline uint64_t splitmix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

}  // namespace detail

using detail::splitmix64;

inline void set_frozen(bool frozen) { detail::frozen_slot() = frozen; }
inline bool is_frozen() { return detail::frozen_slot(); }

inline void set_seed(uint64_t seed) {
    detail::seed_slot() = seed;
    detail::has_seed_slot() = true;
}
inline void clear_seed() {
    detail::seed_slot() = 0;
    detail::has_seed_slot() = false;
}
inline bool has_seed() { return detail::has_seed_slot(); }
inline uint64_t seed() { return detail::seed_slot(); }

inline void reset(double elapsed = 0.0) { detail::elapsed_slot() = elapsed; }

inline float sim_dt(float dt) { return detail::frozen_slot() ? 0.f : dt; }

inline void advance(float dt) {
    if (!detail::frozen_slot()) detail::elapsed_slot() += static_cast<double>(dt);
}

inline double seconds() { return detail::elapsed_slot(); }

// No seed is a real answer here, distinct from seeding with any value.
inline std::optional<uint64_t> try_seed_for(uint64_t salt) {
    if (!detail::has_seed_slot()) return std::nullopt;
    return detail::splitmix64(detail::seed_slot() ^ salt);
}

inline std::optional<uint64_t> try_seed_for(std::string_view label) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : label) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return try_seed_for(h);
}

// Convenience form for callers that always want a stream; it falls back to a
// documented base when nothing was seeded.
inline uint64_t seed_for(uint64_t salt) {
    return try_seed_for(salt).value_or(detail::splitmix64(1337ULL ^ salt));
}

inline uint64_t seed_for(std::string_view label) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : label) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return seed_for(h);
}

}  // namespace deterministic_clock
}  // namespace afterhours
