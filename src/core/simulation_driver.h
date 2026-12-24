#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <thread>

#include "entity_helper.h"
#include "system.h"

namespace afterhours {

// Headless, deterministic driver for a SystemManager: exact fixed ticks with
// synthetic dt and no render calls, for tests, bots and replays.
//
// The driver owns its world, exposed via collection(). Two drivers never
// share entities, and stepping one cannot touch the other's world or the
// global default collection. step()/advance()/run_until() bind the owned
// collection with EntityHelper::ScopedCollection for the whole call, so
// EntityHelper use inside systems (queries, spawns, markIDForCleanup) and
// the SystemManager's membership lists resolve against it; outside a call,
// build through collection() or bind it yourself.
//
// One tick runs the fixed systems then the update systems, both with the
// fixed dt. Cleanup ordering matches SystemManager::run(): flagged
// entities are swept once, after a call's ticks, never between them -- an
// entity flagged on tick 1 of step(3) is still visited on ticks 2 and 3,
// as in run(), and is gone when step() returns. A mid-call pause defers
// the sweep, freezing pending removals with the world.
//
// pause()/finish() from a system take effect before the next tick, and
// step(n) returns the ticks actually run. run_until() checks its predicate
// before demanding a running state, so a paused world whose predicate
// already holds succeeds. Driver calls (and reset()) made from inside a
// system on the same driver are ignored.
//
// reset() restarts the owned world via reset_for_new_session(): ids
// restart at 0, so rebuilding the same world in the same order reproduces
// it identically. The id restart is process-wide, so do not keep using
// another collection's entities across a reset. Systems, fixed step and
// speed survive; system-internal state is the system's own to clear.
struct SimulationDriver {
    enum class State { Idle, Running, Paused, Finished, Failed };

    SystemManager systems;
    float speed = 1.f;

    EntityCollection &collection() { return world; }
    const EntityCollection &collection() const { return world; }

    State state() const { return sim_state; }
    bool running() const { return sim_state == State::Running; }
    bool finished() const { return sim_state == State::Finished; }
    bool failed() const { return sim_state == State::Failed; }
    // Empty unless the driver failed; the first reason wins.
    const std::string &failure_reason() const { return failure; }
    uint64_t tick_count() const { return tick_count_; }
    float fixed_step() const { return systems.fixed_tick_rate; }
    float elapsed() const { return static_cast<float>(tick_count_) * systems.fixed_tick_rate; }

    // Non-finite or non-positive steps are ignored, keeping the old rate.
    void set_fixed_step(float dt) {
        if (std::isfinite(dt) && dt > 0.f) systems.fixed_tick_rate = dt;
    }

    void begin() {
        if (sim_state == State::Idle) sim_state = State::Running;
    }
    void pause() {
        if (sim_state == State::Running) sim_state = State::Paused;
    }
    void resume() {
        if (sim_state == State::Paused) sim_state = State::Running;
    }
    void finish() {
        if (sim_state == State::Running || sim_state == State::Paused)
            sim_state = State::Finished;
        // Outside a driver call no system is iterating, so pending removals
        // can be swept now. Mid-call, the call's own sweep handles it.
        if (sim_state == State::Finished && !driving) sweep_cleanup();
    }
    // Terminal until reset(), Idle included; a finished run keeps its ending.
    void fail(std::string reason) {
        if (sim_state == State::Finished || sim_state == State::Failed)
            return;
        sim_state = State::Failed;
        failure = reason.empty() ? "unspecified failure" : std::move(reason);
        if (!driving) sweep_cleanup();
    }
    void reset() {
        if (driving) return;
        world.reset_for_new_session();
        sim_state = State::Idle;
        failure.clear();
        tick_count_ = 0;
        carry = 0.0;
        systems.accumulator = 0.f;
        cleanup_pending = false;
    }

    // Runs up to n ticks, stopping early if a system pauses or finishes the
    // simulation. Returns the number of ticks actually run.
    int step(int n = 1) {
        if (driving || !running() || n <= 0 || !rate_valid()) return 0;
        EntityHelper::ScopedCollection bind(world);
        DrivingGuard guard(*this);
        const int done = run_ticks(n);
        end_of_call_cleanup(done);
        return done;
    }

    // Live-host entry: converts dt * speed into whole fixed ticks, carrying
    // the remainder. NaN/infinite dt or speed runs nothing; a huge finite
    // dt is capped without overflow and its unrun remainder stays in the
    // carry. Ticks a mid-batch pause leaves unrun are refunded to the
    // carry, so resuming does not lose them. Returns ticks actually run.
    int advance(float dt) {
        if (driving || !running() || !rate_valid()) return 0;
        if (!std::isfinite(dt) || !std::isfinite(speed) || dt <= 0.f ||
            speed <= 0.f)
            return 0;
        const double rate = static_cast<double>(systems.fixed_tick_rate);
        const double total = carry + static_cast<double>(dt) *
                                         static_cast<double>(speed);
        if (!std::isfinite(total)) return 0;
        const double whole = std::floor(total / rate);
        int n = whole >= static_cast<double>(std::numeric_limits<int>::max())
                    ? std::numeric_limits<int>::max()
                    : static_cast<int>(whole);
        if (n <= 0) {
            carry = total;
            return 0;
        }
        if (systems.max_fixed_ticks > 0 && n > systems.max_fixed_ticks) {
            // Like fixed_tick_all: cap the batch, drop the capped excess,
            // keep only the sub-tick remainder.
            n = systems.max_fixed_ticks;
            carry = total - whole * rate;
        } else {
            carry = total - static_cast<double>(n) * rate;
        }
        const int done = step(n);
        if (done < n) carry += static_cast<double>(n - done) * rate;
        return done;
    }

    // Both predicates must hold at one check, under the world binding.
    bool run_until(const std::function<bool()> &done, int max_ticks,
                   const std::function<bool()> &deferred_drained = {}) {
        return run_until_bounded(done, deferred_drained, max_ticks,
                                 std::nullopt);
    }

    // Pausing doesn't stop the clock, and the driver isn't thread-safe.
    bool run_until_wall(const std::function<bool()> &done,
                        std::chrono::steady_clock::duration timeout,
                        const std::function<bool()> &deferred_drained = {}) {
        return run_until_bounded(done, deferred_drained, std::nullopt,
                                 std::chrono::steady_clock::now() + timeout);
    }

   private:
    struct DrivingGuard {
        SimulationDriver &driver;
        explicit DrivingGuard(SimulationDriver &d) : driver(d) {
            driver.driving = true;
        }
        ~DrivingGuard() { driver.driving = false; }
        DrivingGuard(const DrivingGuard &) = delete;
        DrivingGuard &operator=(const DrivingGuard &) = delete;
    };

    bool rate_valid() const {
        return std::isfinite(systems.fixed_tick_rate) &&
               systems.fixed_tick_rate > 0.f;
    }

    // Exactly one bound is set.
    bool run_until_bounded(
        const std::function<bool()> &done,
        const std::function<bool()> &deferred_drained,
        std::optional<int> max_ticks,
        std::optional<std::chrono::steady_clock::time_point> deadline) {
        if (driving) return false;
        // Failure outranks a satisfied predicate.
        if (sim_state == State::Failed) return false;
        EntityHelper::ScopedCollection bind(world);
        DrivingGuard guard(*this);
        const auto satisfied = [&] {
            return done && done() &&
                   (!deferred_drained || deferred_drained());
        };
        if (satisfied()) {
            if (sim_state == State::Idle) return false;
            sim_state = State::Finished;
            sweep_cleanup();
            return true;
        }
        if (sim_state == State::Idle || sim_state == State::Finished)
            return false;
        if (max_ticks && (!running() || *max_ticks <= 0 || !rate_valid()))
            return false;
        if (deadline && running() && !rate_valid()) return false;

        int completed = 0;
        bool reached = false;
        while (true) {
            if (max_ticks && completed >= *max_ticks) break;
            if (sim_state == State::Finished || sim_state == State::Failed)
                break;
            if (max_ticks && !running()) break;
            if (deadline && std::chrono::steady_clock::now() >= *deadline)
                break;
            if (running()) {
                tick_once();
                ++completed;
            } else {
                std::this_thread::sleep_until(std::min(
                    *deadline, std::chrono::steady_clock::now() +
                                   std::chrono::milliseconds(1)));
            }
            if (sim_state == State::Failed) break;
            if (satisfied()) {
                reached = true;
                break;
            }
        }
        if (reached) {
            sim_state = State::Finished;
            sweep_cleanup();
            return true;
        }
        end_of_call_cleanup(completed);
        return false;
    }

    void tick_once() {
        world.merge_entity_arrays();
        auto &entities = world.get_entities_for_mod();
        const float dt = systems.fixed_tick_rate;
        systems.fixed_tick(entities, dt);
        systems.tick(entities, dt);
        ++tick_count_;
    }

    int run_ticks(int n) {
        int done = 0;
        while (done < n) {
            if (!running()) break;
            tick_once();
            ++done;
        }
        return done;
    }

    void sweep_cleanup() {
        world.cleanup();
        cleanup_pending = false;
    }

    // The run()-style sweep: once per call, and only once the call is not
    // frozen mid-batch by a pause.
    void end_of_call_cleanup(int ticks_run) {
        if (ticks_run <= 0 && !cleanup_pending) return;
        if (sim_state == State::Paused) {
            cleanup_pending = true;
            return;
        }
        sweep_cleanup();
    }

    EntityCollection world;
    State sim_state = State::Idle;
    std::string failure;
    uint64_t tick_count_ = 0;
    double carry = 0.0;
    bool driving = false;
    bool cleanup_pending = false;
};

}
