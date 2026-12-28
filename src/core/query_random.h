#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>

#include "hash.h"

namespace afterhours::detail {

struct QueryRandom {
  std::uint64_t state;

  explicit QueryRandom(std::uint64_t seed) : state(seed) {}

  std::uint64_t next() {
    const std::uint64_t out = splitmix64(state);
    state += SPLITMIX64_INCREMENT;
    return out;
  }
};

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
    return QueryRandom(splitmix64(now ^ (mine * SPLITMIX64_INCREMENT)));
  }();
  return unbiased_index(count, [] { return rng.next(); });
}

}
