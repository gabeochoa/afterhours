#pragma once

#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>

#include "entity_helper.h"
#include "system.h"

namespace afterhours {

// Owned world bound for whole step/advance/run_until; outside, use collection() or bind it.
// Fixed then update, no render. Cleanup once after call; pause defers sweep.
// Pause/finish stop before next tick; same-driver calls/reset inside a system ignored.
// Reset restarts ids process-wide; systems/step/speed survive, their state is not cleared.
struct SimulationDriver {
    enum class State { Idle, Running, Paused, Finished };

    SystemManager systems;
    float speed = 1.f;

    EntityCollection &collection() { return world; }
    const EntityCollection &collection() const { return world; }

    State state() const { return sim_state; }
    bool running() const { return sim_state == State::Running; }
    bool finished() const { return sim_state == State::Finished; }
    uint64_t tick_count() const { return tick_count_; }
    float fixed_step() const { return systems.fixed_tick_rate; }
    float elapsed() const { return static_cast<float>(tick_count_) * systems.fixed_tick_rate; }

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
        if (sim_state == State::Finished && !driving) sweep_cleanup();
    }
    void reset() {
        if (driving) return;
        world.reset_for_new_session();
        sim_state = State::Idle;
        tick_count_ = 0;
        carry = 0.0;
        systems.accumulator = 0.f;
        cleanup_pending = false;
    }

    int step(int n = 1) {
        if (driving || !running() || n <= 0 || !rate_valid()) return 0;
        EntityHelper::ScopedCollection bind(world);
        DrivingGuard guard(*this);
        const int done = run_ticks(n);
        end_of_call_cleanup(done);
        return done;
    }

    // Non-finite runs nothing; huge finite capped, paused unrun ticks refunded.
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
            // Cap drops excess, keeps sub-tick remainder.
            n = systems.max_fixed_ticks;
            carry = total - whole * rate;
        } else {
            carry = total - static_cast<double>(n) * rate;
        }
        const int done = step(n);
        if (done < n) carry += static_cast<double>(n - done) * rate;
        return done;
    }

    // Predicate before running check; Idle never succeeds, success finishes.
    bool run_until(const std::function<bool()> &done, int max_ticks) {
        if (driving) return false;
        EntityHelper::ScopedCollection bind(world);
        DrivingGuard guard(*this);
        const auto satisfied = [&] { return done && done(); };
        if (satisfied()) {
            if (sim_state == State::Idle) return false;
            sim_state = State::Finished;
            sweep_cleanup();
            return true;
        }
        if (!running() || max_ticks <= 0 || !rate_valid()) return false;
        int completed = 0;
        bool reached = false;
        while (completed < max_ticks) {
            if (!running()) break;
            tick_once();
            ++completed;
            if (satisfied()) {
                reached = true;
                break;
            }
        }
        if (reached) sim_state = State::Finished;
        end_of_call_cleanup(completed);
        return reached;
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
    uint64_t tick_count_ = 0;
    double carry = 0.0;
    bool driving = false;
    bool cleanup_pending = false;
};

}
