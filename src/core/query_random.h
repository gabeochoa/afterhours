#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace afterhours::detail {

// Splitmix64, one stream per thread, when RandomEngine is off.
struct QueryRandom {
  std::uint64_t state;

  explicit QueryRandom(std::uint64_t seed) : state(seed) {}

  std::uint64_t next() {
    state += 0x9e3779b97f4a7c15ULL;
    return mix(state);
  }

  static std::uint64_t mix(std::uint64_t z) {
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
  }
};

// Reject leftover draws so bounded picks carry no modulo bias.
template <typename Next>
inline std::size_t unbiased_index(std::size_t count, Next &&next) {
  const auto bound = static_cast<std::uint64_t>(count);
  const std::uint64_t threshold = (std::uint64_t{0} - bound) % bound;
  for (;;) {
    const std::uint64_t draw = next();
    if (draw >= threshold)
      return static_cast<std::size_t>(draw % bound);
  }
}

inline std::size_t query_random_index(std::size_t count) {
  // Clock plus a sequence number separates threads in one tick.
  static thread_local QueryRandom rng = [] {
    static std::atomic<std::uint64_t> sequence = 0;
    const auto now = static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const std::uint64_t mine =
        sequence.fetch_add(1, std::memory_order_relaxed);
    return QueryRandom(QueryRandom::mix(
        now ^ (mine * 0x9e3779b97f4a7c15ULL)));
  }();
  return unbiased_index(count, [] { return rng.next(); });
}

} // namespace afterhours::detail
