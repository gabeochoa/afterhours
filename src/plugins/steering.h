#pragma once

#include <cmath>
#include <optional>
#include <utility>

namespace afterhours {
namespace steering {

struct FanStep {
    float x;
    float z;
    float dir_x;
    float dir_z;
    float offset; // radians from the desired heading
};

// Try the desired heading first, then a fan either side of it, and return
// the first step the game's walkability accepts. Terrain height, colliders,
// herds, and returning home stay in that callback; a fully blocked fan
// returns nothing, so the agent doesn't move.
template <typename Walkable>
inline std::optional<FanStep> fan_step(float x, float z, float dir_x,
                                       float dir_z, float step,
                                       Walkable&& walkable) {
    static constexpr float kFan[] = {0.f,  0.6f,  -0.6f, 1.2f, -1.2f,
                                     1.9f, -1.9f, 2.6f,  -2.6f};
    const float length = std::sqrt(dir_x * dir_x + dir_z * dir_z);
    if (length < 0.01f || step <= 0.f) return std::nullopt;
    const float base_x = dir_x / length;
    const float base_z = dir_z / length;
    for (float off : kFan) {
        const float c = std::cos(off);
        const float s = std::sin(off);
        const float ux = base_x * c - base_z * s;
        const float uz = base_x * s + base_z * c;
        const float nx = x + ux * step;
        const float nz = z + uz * step;
        if (walkable(nx, nz)) return FanStep{nx, nz, ux, uz, off};
    }
    return std::nullopt;
}

} // namespace steering
} // namespace afterhours
