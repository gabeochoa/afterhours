#pragma once

#include <map>
#include <optional>
#include <string>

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
    bool remove_on_expiry = false;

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

    void reset() { current_time = 0.0f; }

    void set_time(float time) { current_time = time; }

    void add_time(float delta) {
      if (!paused) {
        current_time += delta;
      }
    }

    void pause() { paused = true; }

    void resume() { paused = false; }

    // Returns true if timer triggered (reached reset_time)
    bool update(float delta) {
      if (paused)
        return false;

      current_time += delta;
      if (is_ready()) {
        if (auto_reset) {
          reset();
        }
        return true;
      }
      return false;
    }
  };

  enum class Expiry { Keep, Remove, Restart };

  struct Clock {
    float duration = 0.0f;
    float elapsed = 0.0f;
    Expiry expiry = Expiry::Keep;
    bool paused = false;
    bool fired_this_update = false;
    bool finished = false; // a zero duration still fires exactly once

    Clock() = default;
    Clock(float duration_, Expiry expiry_)
        : duration(duration_), expiry(expiry_) {}

    [[nodiscard]] bool expired() const { return elapsed >= duration; }
    // Edge latch until next update; test(0) would clear a trigger latch.
    [[nodiscard]] bool fired() const { return fired_this_update; }
    [[nodiscard]] float progress() const {
      return duration > 0.0f ? std::min(1.0f, elapsed / duration) : 1.0f;
    }
    [[nodiscard]] float remaining() const {
      return std::max(0.0f, duration - elapsed);
    }
    void restart() {
      elapsed = 0.0f;
      fired_this_update = false;
      finished = false;
    }
    bool update(float dt) {
      fired_this_update = false;
      if (paused || dt < 0.0f || finished) return false;
      elapsed += dt;
      if (!expired()) return false;
      fired_this_update = true;
      if (expiry == Expiry::Restart) elapsed = 0.0f; else finished = true;
      return true;
    }
  };

  // Register one update system per tag (register_tagged).
  template <typename Tag> struct TaggedTimer : BaseComponent {
    using tag = Tag;
    Clock clock;
    TaggedTimer() = default;
    explicit TaggedTimer(float duration, Expiry expiry = Expiry::Keep)
        : clock(duration, expiry) {}
    [[nodiscard]] bool expired() const { return clock.expired(); }
    [[nodiscard]] bool fired() const { return clock.fired(); }
    [[nodiscard]] float progress() const { return clock.progress(); }
    [[nodiscard]] float remaining() const { return clock.remaining(); }
    [[nodiscard]] float elapsed() const { return clock.elapsed; }
  };

  struct HasTimers : BaseComponent {
    std::map<std::string, Clock> timers;

    Clock &start(const std::string &name, float duration,
                 Expiry expiry = Expiry::Keep) {
      return timers[name] = Clock(duration, expiry);
    }
    [[nodiscard]] bool has(const std::string &name) const {
      return timers.contains(name);
    }
    [[nodiscard]] const Clock *get(const std::string &name) const {
      const auto it = timers.find(name);
      return it == timers.end() ? nullptr : &it->second;
    }
    [[nodiscard]] Clock *get(const std::string &name) {
      const auto it = timers.find(name);
      return it == timers.end() ? nullptr : &it->second;
    }
    [[nodiscard]] bool fired(const std::string &name) const {
      const Clock *c = get(name);
      return c && c->fired();
    }
    bool cancel(const std::string &name) { return timers.erase(name) > 0; }
    void update(float dt) {
      for (auto it = timers.begin(); it != timers.end();) {
        const bool fired = it->second.update(dt);
        if (fired && it->second.expiry == Expiry::Remove)
          it = timers.erase(it);
        else
          ++it;
      }
    }
  };

  struct TriggerOnDt : BaseComponent {
    float reset;
    float current;
    int fire_count = 0;

    explicit TriggerOnDt(float time_to_pass)
        : reset(time_to_pass), current(0.0f) {}

    [[nodiscard]] bool fired() const { return fired_this_update; }
    void clear() { fired_this_update = false; }

    void advance(float dt) {
      fired_this_update = false;
      if (dt < 0.0f) return;
      current += dt;
      if (current >= reset) {
        current = 0.0f;
        fired_this_update = true;
        ++fire_count;
      }
    }

    [[nodiscard]] bool test(float dt) {
      advance(dt);
      return fired_this_update;
    }

    void reset_timer() {
      current = 0.0f;
      fired_this_update = false;
    }

  private:
    bool fired_this_update = false;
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
    EntityQuery(ec).whereHasComponent<HasTimers>().for_each([&](Entity &e) {
      for (const auto &[name, c] : e.get<HasTimers>().timers) {
        const float r = c.paused ? -1.f : c.remaining();
        if (r > 0.f && (!best || r < *best)) best = r;
      }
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
    virtual void for_each_with(Entity &entity, HasTimer &timer,
                               float delta) override {
      const bool remove = timer.remove_on_expiry && !timer.auto_reset;
      if (timer.update(delta) && remove)
        entity.removeComponent<HasTimer>(); // timer dangles past here
    }
  };

  template <typename Tag>
  struct TaggedTimerUpdateSystem : System<TaggedTimer<Tag>> {
    void for_each_with(Entity &entity, TaggedTimer<Tag> &timer,
                       float delta) override {
      const bool remove = timer.clock.expiry == Expiry::Remove;
      if (timer.clock.update(delta) && remove)
        entity.removeComponent<TaggedTimer<Tag>>();
    }
  };

  struct NamedTimerUpdateSystem : System<HasTimers> {
    void for_each_with(Entity &, HasTimers &timers, float delta) override {
      timers.update(delta);
    }
  };

  struct TriggerUpdateSystem : System<TriggerOnDt> {
    virtual void for_each_with(Entity &, TriggerOnDt &trigger,
                               float delta) override {
      trigger.advance(delta);
    }
  };

  template <typename Tag>
  static void register_tagged(SystemManager &sm) {
    sm.register_update_system(std::make_unique<TaggedTimerUpdateSystem<Tag>>());
  }

  static void add_singleton_components(Entity &) {}

  static void enforce_singletons(SystemManager &) {}

  static void register_update_systems(SystemManager &sm) {
    sm.register_update_system(std::make_unique<TimerUpdateSystem>());
    sm.register_update_system(std::make_unique<NamedTimerUpdateSystem>());
    sm.register_update_system(std::make_unique<TriggerUpdateSystem>());
  }
};

struct TimerPlugin {
  void install(PluginContext &ctx) const {
    ctx.add_system(Stage::Update, std::make_unique<timer::TimerUpdateSystem>());
    ctx.add_system(Stage::Update,
                   std::make_unique<timer::NamedTimerUpdateSystem>());
    ctx.add_system(Stage::Update,
                   std::make_unique<timer::TriggerUpdateSystem>());
  }
};
static_assert(InstallablePlugin<TimerPlugin>);

// Compile-time verification that timer satisfies the PluginCore concept
static_assert(developer::PluginCore<timer>,
              "timer must implement the core plugin interface");

} // namespace afterhours
