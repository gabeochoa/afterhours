#pragma once

#include <optional>

#include "../core/base_component.h"
#include "../ecs.h"
#include "../core/system.h"
#include "../developer.h"
#include "../logging.h"

namespace afterhours {

struct timer : developer::Plugin {
  // Component for entities with timers/cooldowns
  struct HasTimer : BaseComponent {
    float reset_time = 0.0f;
    float current_time = 0.0f;
    bool auto_reset = false;
    bool paused = false;
    // Fires the update system recorded and the game has not consumed yet.
    // An auto-reset timer resets itself in the same call that fires it, so
    // without this a system-driven timer was never observable at all.
    int pending = 0;
    bool fired_since_reset = false;

    HasTimer() = default;
    explicit HasTimer(float reset_time, bool auto_reset = false)
        : reset_time(reset_time), current_time(0.0f), auto_reset(auto_reset),
          paused(false) {}

    [[nodiscard]] bool is_ready() const { return current_time >= reset_time; }

    [[nodiscard]] float get_progress() const {
      if (reset_time <= 0.0f)
        return 1.0f;
      return current_time / reset_time;
    }

    [[nodiscard]] float get_remaining() const {
      return std::max(0.0f, reset_time - current_time);
    }

    void reset() {
      current_time = 0.0f;
      pending = 0;
      fired_since_reset = false;
    }

    void set_time(float time) {
      current_time = time;
      fired_since_reset = false;
    }

    [[nodiscard]] int pending_fires() const { return pending; }

    int consume_fires() {
      const int fires = pending;
      pending = 0;
      return fires;
    }

    void add_time(float delta) {
      if (!paused) {
        current_time += delta;
      }
    }

    void pause() { paused = true; }

    void resume() { paused = false; }

    // Advance and record every fire for consume_fires(). This is what the
    // update system calls. Overshoot carries: a 1s auto-reset timer
    // stepped 2.5s owes two fires and sits at 0.5s, instead of owing one
    // and losing the half second. A timer without auto-reset fires once
    // and stays ready.
    int advance(float delta) {
      if (paused)
        return 0;
      current_time += delta;
      if (reset_time <= 0.0f) {
        if (fired_since_reset)
          return 0;
        fired_since_reset = true;
        pending += 1;
        return 1;
      }
      if (!auto_reset) {
        if (!is_ready() || fired_since_reset)
          return 0;
        fired_since_reset = true;
        pending += 1;
        return 1;
      }
      if (current_time < reset_time)
        return 0;
      const int fires = static_cast<int>(current_time / reset_time);
      current_time -= static_cast<float>(fires) * reset_time;
      pending += fires;
      return fires;
    }

    // Manual use: advance and report the fire to this caller, so the same
    // fire is not also waiting in pending_fires(). A ready timer without
    // auto-reset still answers true, as it always has.
    bool update(float delta) {
      if (paused)
        return false;
      const int fires = advance(delta);
      pending -= fires;
      return fires > 0 || is_ready();
    }
  };

  // Component for one-shot triggers
  struct TriggerOnDt : BaseComponent {
    float reset;
    float current;
    // Fires the update system recorded and the game has not consumed yet.
    int pending = 0;

    explicit TriggerOnDt(float time_to_pass)
        : reset(time_to_pass), current(0.0f) {}

    [[nodiscard]] int pending_fires() const { return pending; }

    int consume_fires() {
      const int fires = pending;
      pending = 0;
      return fires;
    }

    // Advance and record every fire for consume_fires(), carrying the
    // overshoot instead of zeroing it, so a trigger stepped past its
    // deadline does not drift later every cycle.
    int advance(float dt) {
      current += dt;
      if (reset <= 0.0f) {
        current = 0.0f;
        pending += 1;
        return 1;
      }
      if (current < reset)
        return 0;
      const int fires = static_cast<int>(current / reset);
      current -= static_cast<float>(fires) * reset;
      pending += fires;
      return fires;
    }

    // Manual use: the caller sees the fire it caused, so it is not also
    // left pending. Do not call this and run TriggerUpdateSystem on the
    // same trigger; that advances it twice a frame, which is how the
    // catalog example's 1.5s trigger used to fire at 0.8s.
    [[nodiscard]] bool test(float dt) {
      const int fires = advance(dt);
      pending -= fires;
      return fires > 0;
    }

    void reset_timer() {
      current = 0.0f;
      pending = 0;
    }
  };

  // Earliest pending deadline across registered timers, in seconds (the same
  // units update() advances). Paused and already-ready timers never become
  // due on their own, so they do not count; none pending -> nullopt.
  [[nodiscard]] static inline std::optional<float> next_deadline(
      EntityCollection &ec) {
    std::optional<float> best;
    EntityQuery(ec).whereHasComponent<HasTimer>().for_each([&](Entity &e) {
      const auto &t = e.get<HasTimer>();
      const float r = t.paused ? -1.f : t.get_remaining();
      if (r > 0.f && (!best || r < *best)) best = r;
    });
    EntityQuery(ec).whereHasComponent<TriggerOnDt>().for_each([&](Entity &e) {
      const auto &t = e.get<TriggerOnDt>();
      const float r = t.reset - t.current;
      if (r > 0.f && (!best || r < *best)) best = r;
    });
    return best;
  }

  // System to update all timers
  struct TimerUpdateSystem : System<HasTimer> {
    virtual void for_each_with(Entity &, HasTimer &timer,
                               float delta) override {
      timer.advance(delta);
    }
  };

  // System to update triggers
  struct TriggerUpdateSystem : System<TriggerOnDt> {
    virtual void for_each_with(Entity &, TriggerOnDt &trigger,
                               float delta) override {
      trigger.advance(delta);
    }
  };

  static void add_singleton_components(Entity &) {}

  static void enforce_singletons(SystemManager &) {}

  static void register_update_systems(SystemManager &sm) {
    sm.register_update_system(std::make_unique<TimerUpdateSystem>());
    sm.register_update_system(std::make_unique<TriggerUpdateSystem>());
  }
};

struct TimerPlugin {
  void install(PluginContext &ctx) const {
    ctx.add_system(Stage::Update, std::make_unique<timer::TimerUpdateSystem>());
    ctx.add_system(Stage::Update,
                   std::make_unique<timer::TriggerUpdateSystem>());
  }
};
static_assert(InstallablePlugin<TimerPlugin>);

// Compile-time verification that timer satisfies the PluginCore concept
static_assert(developer::PluginCore<timer>,
              "timer must implement the core plugin interface");

} // namespace afterhours
