#pragma once

#include "../random_engine.h"
#include "../sim_clock.h"

#include <cstdint>

namespace afterhours {
namespace deterministic_clock {

inline void set_seed(uint64_t seed) {
    global().set_seed(seed);
    RandomEngine::get().set_seed(static_cast<std::uint32_t>(
        *global().try_seed_for("afterhours.RandomEngine")));
    if (auto *backend = detail::backend_seed)
        backend(static_cast<unsigned int>(
            *global().try_seed_for("afterhours.backend")));
}

}  // namespace deterministic_clock
}  // namespace afterhours
