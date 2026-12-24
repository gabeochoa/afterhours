#pragma once

#include <functional>
#include <memory>
#include <utility>

#include "../core/system.h"

namespace afterhours {

template <typename Fn>
struct LambdaUpdateSystem : System<> {
    Fn fn;
    explicit LambdaUpdateSystem(Fn&& f) : fn(std::forward<Fn>(f)) {}
    // Non-const: SINGLE_RENDER_PASS drops the const pass.
    void once(float dt) override { fn(dt); }
};

template <typename Fn>
struct LambdaRenderSystem : System<> {
    Fn fn;
    explicit LambdaRenderSystem(Fn&& f) : fn(std::forward<Fn>(f)) {}
    void once(float dt) override { fn(dt); }
};

template <typename Fn>
inline std::unique_ptr<SystemBase> make_update_system(Fn&& fn) {
    return std::make_unique<LambdaUpdateSystem<std::decay_t<Fn>>>(
        std::forward<Fn>(fn));
}

template <typename Fn>
inline std::unique_ptr<SystemBase> make_render_system(Fn&& fn) {
    return std::make_unique<LambdaRenderSystem<std::decay_t<Fn>>>(
        std::forward<Fn>(fn));
}

}  // namespace afterhours
