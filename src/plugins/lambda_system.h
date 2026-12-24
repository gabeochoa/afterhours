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
    void once(float dt) override { fn(dt); }
};

template <typename Fn>
struct LambdaRenderSystem : System<> {
    Fn fn;
    explicit LambdaRenderSystem(Fn&& f) : fn(std::forward<Fn>(f)) {}
    // Non-const, like the update one. The const once() this used to
    // override is the pass AFTERHOURS_SINGLE_RENDER_PASS drops, so flipping
    // that define deleted every lambda render system without a word; a
    // mutable lambda also couldn't compile here before.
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
