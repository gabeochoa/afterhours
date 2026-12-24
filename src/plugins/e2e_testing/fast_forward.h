#pragma once

// A browser suite at real time is a suite nobody runs. Native headless
// steps fixed dt as fast as the CPU allows; on the web the loop yields to
// requestAnimationFrame once a frame (raylib sleeps in WindowShouldClose),
// so two hundred scripts take real minutes and background throttling makes
// valid waits time out.
//
// This runs many fixed-dt steps inside one browser frame, bounded by a
// step cap and a wall budget, and renders once at the end plus whenever a
// command is waiting on a render. The budget is the important bound: a
// slice that runs for a second is a frozen tab Chrome may kill, and the
// harness cannot poll the exit hook while it runs.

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
    // One fixed-dt step: runner, systems, whatever the host ticks.
    std::function<void()> update;
    // May be empty when update already draws, which is the shape a
    // RunConfig frame callback has. Then every step renders into the
    // canvas and the browser presents the last one at the yield.
    std::function<void()> render;
    std::function<bool()> finished;
    // A screenshot_fresh or a UI lookup waiting on a render checkpoint.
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
        // One step always runs: a step longer than the budget would
        // otherwise never run, and the suite would sit at running forever.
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
