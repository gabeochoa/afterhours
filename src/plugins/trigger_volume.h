#pragma once

// Entrants are local ids; multiplayer replication is the game's job.

#include <algorithm>
#include <cmath>
#include <functional>
#include <unordered_set>
#include <vector>

#include "../core/base_component.h"
#include "../core/system.h"
#include "../developer.h"
#include "../ecs.h"

namespace afterhours {

struct trigger_volume : developer::Plugin {

  struct AABB {
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    float z = 0.f, d = 0.f; // d==0 means 2D: z is ignored
    [[nodiscard]] bool contains(float px, float py, float pz = 0.f) const {
      if (px < x || px > x + w || py < y || py > y + h) return false;
      return d == 0.f || (pz >= z && pz <= z + d);
    }
  };

  struct Candidate {
    EntityID id = -1;
    float x = 0.f, y = 0.f, z = 0.f;
  };

  enum class Phase { Empty, Occupied, Complete };

  struct Volume {
    AABB bounds{};
    int required_count = 1;          // entrants needed for Complete
    float presence_rate = 6.f;       // exp. approach rate, per second
    std::function<bool(EntityID)> validator; // empty = accept all

    std::unordered_set<EntityID> entrants;
    std::vector<EntityID> entered; // last update() only
    std::vector<EntityID> exited;
    float presence = 0.f;

    [[nodiscard]] int count() const { return (int)entrants.size(); }
    [[nodiscard]] bool inside(EntityID id) const { return entrants.count(id) != 0; }
    [[nodiscard]] Phase phase() const {
      if (entrants.empty()) return Phase::Empty;
      return count() >= std::max(1, required_count) ? Phase::Complete
                                                     : Phase::Occupied;
    }
    [[nodiscard]] float progress() const {
      return std::clamp((float)count() / (float)std::max(1, required_count),
                        0.f, 1.f);
    }

    void update(const std::vector<Candidate> &candidates, float dt) {
      std::unordered_set<EntityID> next;
      for (const auto &c : candidates) {
        if (!bounds.contains(c.x, c.y, c.z)) continue;
        if (validator && !validator(c.id)) continue;
        next.insert(c.id);
      }
      entered.clear();
      exited.clear();
      for (EntityID id : next)
        if (!entrants.count(id)) entered.push_back(id);
      for (EntityID id : entrants)
        if (!next.count(id)) exited.push_back(id);
      entrants = std::move(next);

      const float target = 1.f - static_cast<float>(entrants.empty());
      // Frame-rate independent; stays in [0,1].
      const float k = dt <= 0.f ? 1.f : 1.f - std::exp(-presence_rate * dt);
      presence = std::clamp(presence + (target - presence) * k, 0.f, 1.f);
    }

    void reset() {
      entrants.clear();
      entered.clear();
      exited.clear();
      presence = 0.f;
    }
  };


  // -------------------------------------------------------------------------
  // "Stand in the circle together": the interaction built on a Volume.
  //
  // Volume's presence is an exponential feel value; a trigger needs linear
  // time a designer can say out loud ("two seconds"), a cooldown, and a
  // latch so standing in the pad does not fire it again. The game keeps its
  // trigger types, validation rules, and what firing does.
  enum class Entrants {
    One,   // anybody
    Count, // required_count of them
    All,   // every candidate passed in -- the caller decides who is eligible
           // (all players, all players in the building) by who it passes
  };
  enum class DwellPhase { Idle, Filling, Cooldown, Latched };

  struct DwellConfig {
    float fill_seconds = 2.f;
    float cooldown_seconds = 0.f;
    float decay_per_second = 1.f; // dwell seconds lost a second when unsatisfied
    Entrants need = Entrants::One;
    int required_count = 1;
    bool require_empty_to_rearm = true;
  };

  // Plain data: what a save or a network snapshot carries. The validation
  // callback cannot serialize, so its last answer does -- a client draws
  // the pad blocked without re-running the server's rule.
  struct DwellState {
    float dwell = 0.f;
    float cooldown = 0.f;
    bool latched = false;
    bool last_validation_result = true;
    int times_fired = 0;
  };

  struct DwellTrigger {
    Volume volume;
    DwellConfig config;
    DwellState state;
    std::function<bool()> validate; // empty = always valid

    [[nodiscard]] float progress() const {
      return config.fill_seconds > 0.f
                 ? std::clamp(state.dwell / config.fill_seconds, 0.f, 1.f)
                 : 0.f;
    }
    [[nodiscard]] DwellPhase phase() const {
      if (state.cooldown > 0.f) return DwellPhase::Cooldown;
      if (state.latched) return DwellPhase::Latched;
      return state.dwell > 0.f ? DwellPhase::Filling : DwellPhase::Idle;
    }
    [[nodiscard]] bool satisfied(size_t eligible) const {
      switch (config.need) {
      case Entrants::One: return volume.count() >= 1;
      case Entrants::Count:
        return volume.count() >= std::max(1, config.required_count);
      case Entrants::All:
        return eligible > 0 && volume.count() >= static_cast<int>(eligible);
      }
      return false;
    }

    // True exactly once, on the update the dwell fills.
    bool update(const std::vector<Candidate> &candidates, float dt) {
      volume.update(candidates, dt);
      if (validate)
        state.last_validation_result = validate();
      if (dt <= 0.f)
        return false;
      if (state.latched && volume.entrants.empty())
        state.latched = false;
      if (state.cooldown > 0.f) {
        state.cooldown = std::max(0.f, state.cooldown - dt);
        return false;
      }
      if (state.latched)
        return false;
      if (satisfied(candidates.size()) && state.last_validation_result) {
        state.dwell += dt;
        if (state.dwell >= config.fill_seconds) {
          state.dwell = 0.f;
          state.cooldown = config.cooldown_seconds;
          state.latched = config.require_empty_to_rearm;
          state.times_fired++;
          return true;
        }
      } else {
        state.dwell =
            std::max(0.f, state.dwell - config.decay_per_second * dt);
      }
      return false;
    }

    void reset() {
      volume.reset();
      state = {};
    }
    [[nodiscard]] DwellState snapshot() const { return state; }
    void restore(const DwellState &s) { state = s; }
  };

  struct HasDwellTrigger : BaseComponent {
    DwellTrigger trigger;
    HasDwellTrigger() = default;
    HasDwellTrigger(AABB bounds, DwellConfig config) {
      trigger.volume.bounds = bounds;
      trigger.config = config;
    }
  };

  struct HasTriggerVolume : BaseComponent {
    Volume volume;
    HasTriggerVolume() = default;
    explicit HasTriggerVolume(AABB b, int required = 1) {
      volume.bounds = b;
      volume.required_count = required;
    }
  };

  // Game supplies position reads via make_candidate.
  template <typename TransformType>
  struct UpdateTriggerVolumes : System<HasTriggerVolume> {
    std::function<Candidate(const Entity &, const TransformType &)>
        make_candidate;
    std::vector<Candidate> candidates;

    void for_each_with(Entity &, HasTriggerVolume &hv, float dt) override {
      if (!make_candidate) return;
      candidates.clear();
      EntityQuery().whereHasComponent<TransformType>().for_each_stream(
          [&](Entity &ent) {
            candidates.push_back(
                make_candidate(ent, ent.get<TransformType>()));
          });
      hv.volume.update(candidates, dt);
    }
  };

  static void add_singleton_components(Entity &) {}
  static void enforce_singletons(SystemManager &) {}
  static void register_update_systems(SystemManager &) {}

  template <typename TransformType>
  static void register_update_systems(
      SystemManager &sm,
      std::function<Candidate(const Entity &, const TransformType &)>
          make_candidate) {
    auto sys = std::make_unique<UpdateTriggerVolumes<TransformType>>();
    sys->make_candidate = std::move(make_candidate);
    sm.register_update_system(std::move(sys));
  }
};

static_assert(developer::PluginCore<trigger_volume>,
              "trigger_volume must implement the core plugin interface");

template <typename TransformType> struct TriggerVolumePlugin {
  std::function<trigger_volume::Candidate(const Entity &, const TransformType &)>
      make_candidate{};

  void install(PluginContext &ctx) const {
    auto sys =
        std::make_unique<trigger_volume::UpdateTriggerVolumes<TransformType>>();
    sys->make_candidate = make_candidate;
    ctx.add_system(Stage::Update, std::move(sys));
  }
};

} // namespace afterhours
