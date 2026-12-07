#pragma once
#include <algorithm>
#include <functional>
#include <numeric>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "../core/entity_collection.h"
#include "../developer.h"

namespace afterhours {

// A fixed set of entities recycled onto the desired positions nearest a
// player. Each update() covers the nearest targets; a slot keeps its target
// while that target stays in the nearest set.
//
// Index contract: desired[i] is an identity, not just a slot in an array.
// Pass the same logical positions at the same indices every update (append
// or remove entries, do not reorder). A slot follows its index when the
// position there moves. As a fallback, a target that reappears at exactly a
// slot's current position under a different index is treated as kept: no
// callbacks fire and the slot's index is updated silently. Position equality
// is exact, so this only covers pure reordering, and duplicate positions are
// indistinguishable from each other.
//
// Callbacks: on_acquire fires when a free or recycled slot takes a target,
// on_release when an active slot gives one up. If a slot's target moves,
// on_move fires with the old and new positions (or on_acquire again if no
// on_move is set) and the slot's stored position is refreshed either way.
// Staying put fires nothing.
//
// Ownership: the pool owns the entities it creates. Calling init() again,
// shutdown(), or destroying the pool fires on_release for active slots and
// marks every pool entity cleanup for the collection to sweep. Do not
// destroy, mark cleanup, or sweep pool entities yourself, and do not let the
// collection die before the pool: slots hold RefEntity
// (std::reference_wrapper), so the pool cannot detect an entity that went
// away behind its back. Call shutdown() before tearing the collection down.
struct ProximityPool {
  using FactoryFn = std::function<void(Entity &)>;
  using AcquireFn =
      std::function<void(Entity &, const Vector3Type &, size_t)>;
  using MoveFn = std::function<void(Entity &, const Vector3Type &,
                                    const Vector3Type &, size_t)>;
  using ReleaseFn = std::function<void(Entity &)>;

  ProximityPool() = default;

  ProximityPool(EntityCollection &collection, size_t capacity,
                FactoryFn factory = {}) {
    init(collection, capacity, std::move(factory));
  }

  ProximityPool(const ProximityPool &) = delete;
  ProximityPool &operator=(const ProximityPool &) = delete;

  ProximityPool(ProximityPool &&other) noexcept
      : slots(std::move(other.slots)),
        on_acquire(std::move(other.on_acquire)),
        on_move(std::move(other.on_move)),
        on_release(std::move(other.on_release)) {
    other.slots.clear();
  }

  ProximityPool &operator=(ProximityPool &&other) {
    if (this == &other)
      return *this;
    shutdown();
    slots = std::move(other.slots);
    on_acquire = std::move(other.on_acquire);
    on_move = std::move(other.on_move);
    on_release = std::move(other.on_release);
    other.slots.clear();
    return *this;
  }

  ~ProximityPool() { shutdown(); }

  void init(EntityCollection &collection, size_t capacity,
            FactoryFn factory = {}) {
    shutdown();
    slots.reserve(capacity);
    for (size_t i = 0; i < capacity; ++i) {
      Entity &e = collection.createEntity();
      if (factory)
        factory(e);
      slots.push_back(Slot{RefEntity{e}, -1, Vector3Type{}});
    }
  }

  void shutdown() {
    for (Slot &slot : slots) {
      if (slot.desired >= 0 && on_release)
        on_release(slot.entity.get());
      slot.entity.get().cleanup = true;
    }
    slots.clear();
  }

  void set_on_acquire(AcquireFn cb) { on_acquire = std::move(cb); }

  void set_on_move(MoveFn cb) { on_move = std::move(cb); }

  void set_on_release(ReleaseFn cb) { on_release = std::move(cb); }

  size_t size() const { return slots.size(); }

  size_t active_count() const {
    return static_cast<size_t>(std::count_if(
        slots.begin(), slots.end(),
        [](const Slot &s) { return s.desired >= 0; }));
  }

  OptEntity entity_at(size_t slot) const {
    return slot < slots.size() ? OptEntity{slots[slot].entity} : OptEntity{};
  }

  int desired_at(size_t slot) const {
    return slot < slots.size() ? slots[slot].desired : -1;
  }

  std::optional<Vector3Type> position_at(size_t slot) const {
    if (slot >= slots.size() || slots[slot].desired < 0)
      return std::nullopt;
    return slots[slot].position;
  }

  void update(const Vector3Type &player,
              std::span<const Vector3Type> desired) {
    const std::vector<size_t> targets = nearest_targets(player, desired);
    const std::vector<int> next = assign_slots(targets, desired);
    apply_assignment(next, desired);
  }

private:
  struct Slot {
    RefEntity entity;
    int desired = -1;
    Vector3Type position{};
  };

  std::vector<Slot> slots;
  AcquireFn on_acquire;
  MoveFn on_move;
  ReleaseFn on_release;

  static bool same_position(const Vector3Type &a, const Vector3Type &b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
  }

  std::vector<size_t> nearest_targets(
      const Vector3Type &player,
      std::span<const Vector3Type> desired) const {
    const size_t want = std::min(slots.size(), desired.size());
    std::vector<size_t> targets(desired.size());
    std::iota(targets.begin(), targets.end(), size_t{0});
    std::partial_sort(targets.begin(), targets.begin() + want, targets.end(),
                      [&](size_t a, size_t b) {
                        return distance_sq(desired[a], player) <
                               distance_sq(desired[b], player);
                      });
    targets.resize(want);
    return targets;
  }

  std::vector<int> assign_slots(std::span<const size_t> targets,
                                std::span<const Vector3Type> desired) const {
    std::vector<int> next(slots.size(), -1);
    std::vector<char> claimed(targets.size(), 0);
    const auto claim = [&](size_t slot, size_t ti) {
      claimed[ti] = 1;
      next[slot] = static_cast<int>(targets[ti]);
    };
    const auto target_index = [&](size_t t) -> std::optional<size_t> {
      const auto it = std::find(targets.begin(), targets.end(), t);
      if (it == targets.end())
        return std::nullopt;
      return static_cast<size_t>(it - targets.begin());
    };

    // A slot already sitting exactly on a target keeps that position, even
    // if the target arrived under a different index (pure reordering).
    // Its own index wins when both match.
    for (size_t s = 0; s < slots.size(); ++s) {
      const Slot &slot = slots[s];
      if (slot.desired < 0)
        continue;
      if (const auto own = target_index(static_cast<size_t>(slot.desired));
          own && !claimed[*own] &&
          same_position(desired[targets[*own]], slot.position)) {
        claim(s, *own);
        continue;
      }
      for (size_t ti = 0; ti < targets.size(); ++ti) {
        if (claimed[ti])
          continue;
        if (same_position(desired[targets[ti]], slot.position)) {
          claim(s, ti);
          break;
        }
      }
    }

    // A slot whose index is still a target follows that index, so a moved
    // desired[i] is a move for its slot, not a recycle.
    for (size_t s = 0; s < slots.size(); ++s) {
      if (next[s] >= 0 || slots[s].desired < 0)
        continue;
      if (const auto own =
              target_index(static_cast<size_t>(slots[s].desired));
          own && !claimed[*own])
        claim(s, *own);
    }

    // Whatever is left (free slots, dropped indices, new targets) pairs by
    // distance from each slot's current position.
    struct Pair {
      float dist;
      size_t slot, ti;
    };
    std::vector<Pair> pairs;
    pairs.reserve(slots.size() * targets.size());
    for (size_t s = 0; s < slots.size(); ++s) {
      if (next[s] >= 0)
        continue;
      for (size_t ti = 0; ti < targets.size(); ++ti) {
        if (claimed[ti])
          continue;
        pairs.push_back(
            Pair{distance_sq(slots[s].position, desired[targets[ti]]), s, ti});
      }
    }
    std::sort(pairs.begin(), pairs.end(),
              [](const Pair &a, const Pair &b) { return a.dist < b.dist; });
    for (const auto &p : pairs) {
      if (next[p.slot] >= 0 || claimed[p.ti])
        continue;
      claim(p.slot, p.ti);
    }
    return next;
  }

  void apply_assignment(std::span<const int> next,
                        std::span<const Vector3Type> desired) {
    for (size_t s = 0; s < slots.size(); ++s) {
      Slot &slot = slots[s];
      const int fresh = next[s];
      if (fresh < 0) {
        if (slot.desired >= 0 && on_release)
          on_release(slot.entity.get());
        slot.desired = -1;
        continue;
      }
      const Vector3Type &pos = desired[static_cast<size_t>(fresh)];
      if (slot.desired >= 0 && same_position(pos, slot.position)) {
        // Kept: same position, possibly under a new index. Refresh both
        // silently; nothing moved, so no callback fires.
        slot.desired = fresh;
        slot.position = pos;
        continue;
      }
      if (slot.desired == fresh) {
        // Same identity, new position: refresh and report the move.
        const Vector3Type from = slot.position;
        slot.position = pos;
        if (on_move)
          on_move(slot.entity.get(), from, pos,
                  static_cast<size_t>(fresh));
        else if (on_acquire)
          on_acquire(slot.entity.get(), pos, static_cast<size_t>(fresh));
        continue;
      }
      if (slot.desired >= 0 && on_release)
        on_release(slot.entity.get());
      slot.desired = fresh;
      slot.position = pos;
      if (on_acquire)
        on_acquire(slot.entity.get(), pos, static_cast<size_t>(fresh));
    }
  }
};

}
