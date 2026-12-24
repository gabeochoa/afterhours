#pragma once

// Deterministic time and seeding.
//
// The clock itself is src/sim_clock.h, and it's wired in rather than
// decorative: graphics::get_time() reads it after enable(), a fixed step
// owns advancing it and hands systems the already-scaled dt, and an e2e
// runner given the clock measures its waits in simulation seconds.
// graphics::get_wall_time() always answers real time, because a timeout
// that waits on a frozen clock would wait forever.
//
//   deterministic_clock::reset();
//   deterministic_clock::set_seed(42);
//   sm.use_deterministic_clock();  // enables get_time(), fixed steps advance
//
// Parallel worlds should give each SystemManager its own
// deterministic_clock::Clock through set_sim_clock() instead. Those
// clocks carry their own seed and tick count, and a world seeds its own
// RNGStream from clock.seed_for("wind") rather than sharing a global.

#include "../random_engine.h"
#include "../sim_clock.h"

#include <cstdint>

namespace afterhours {
namespace deterministic_clock {

// One seed for the lot: the clock records it, RandomEngine restarts from
// a stream derived from it, and the backend RNG (raylib's, when
// graphics.h is in the program) restarts from another. Deriving instead
// of truncating means two seeds that differ only in their high bits
// don't produce the same run, and the two engines don't walk the same
// sequence either. It does mean the numbers differ from seeding each
// engine with the raw value by hand.
inline void set_seed(uint64_t seed) {
    global().set_seed(seed);
    RandomEngine::get().set_seed(static_cast<std::uint32_t>(
        *global().try_seed_for("afterhours.RandomEngine")));
    if (auto *backend = detail::backend_seed_fn())
        backend(static_cast<unsigned int>(
            *global().try_seed_for("afterhours.backend")));
}

}  // namespace deterministic_clock
}  // namespace afterhours
