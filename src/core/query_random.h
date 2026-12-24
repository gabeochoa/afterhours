#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace afterhours::detail {

// The generator behind gen_random() when the seedable RandomEngine isn't
// compiled in. That profile exists to keep <random> out of the build, so
// this is a dozen lines of splitmix64 rather than an engine, but it still
// has to be a generator per thread: rand() shared one piece of state across
// the process, and two worlds picking entities at the same time raced on it.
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

// A draw in [0, count) with no modulo bias. The 2^64 draws don't divide
// evenly by most counts, so the leftover few at the bottom are rejected and
// redrawn; `rand() % size` instead handed them to the first entities, which
// on a 15-bit rand() is a bias a game can actually feel. Templated on the
// source so a test can script the draws around the threshold.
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
  // One stream per thread, seeded from the clock and a sequence number, so
  // threads that start in the same tick still pick differently. Nothing
  // here is seedable on purpose: a game that needs the same run twice wants
  // AFTER_HOURS_ENABLE_RANDOM, or gen_random(stream).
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
