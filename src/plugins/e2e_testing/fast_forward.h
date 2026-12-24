#pragma once

// Many fixed-dt steps per browser frame, bounded by a step cap and
// a wall budget so a slice cannot freeze the tab.

#include <chrono>
#include <functional>

namespace afterhours::testing {

struct FastForwardOptions {
    int max_steps = 60;
    double budget_ms = 12.0;
};

struct FastForwardResult {
    int steps = 0;
    int renders = 0;
    bool budget_spent = false;
    bool finished = false;
};

struct FastForwardLoop {
    std::function<void()> update;
    // May be empty when update already draws.
    std::function<void()> render;
    std::function<bool()> finished;
    // A command waiting on a render checkpoint.
    std::function<bool()> needs_render;
};

template <typename Now>
inline FastForwardResult run_fast_forward(const FastForwardOptions &options,
                                          const FastForwardLoop &loop,
                                          Now now_seconds) {
    FastForwardResult result;
    if (!loop.update) return result;
    const double started = now_seconds();
    const int cap = options.max_steps > 0 ? options.max_steps : 1;
    bool rendered_last = false;
    while (result.steps < cap) {
        if (loop.finished && loop.finished()) break;
        // One step always runs, however long it takes.
        if (result.steps && options.budget_ms > 0 &&
            (now_seconds() - started) * 1000.0 >= options.budget_ms) {
            result.budget_spent = true;
            break;
        }
        loop.update();
        ++result.steps;
        rendered_last = false;
        if (loop.render && loop.needs_render && loop.needs_render()) {
            loop.render();
            ++result.renders;
            rendered_last = true;
        }
    }
    result.finished = loop.finished && loop.finished();
    if (loop.render && result.steps && !rendered_last) {
        loop.render();
        ++result.renders;
    }
    return result;
}

inline FastForwardResult run_fast_forward(const FastForwardOptions &options,
                                          const FastForwardLoop &loop) {
    return run_fast_forward(options, loop, [] {
        return std::chrono::duration<double>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    });
}

} // namespace afterhours::testing
