#pragma once

#include <deque>
#include <functional>
#include <optional>

#include "../ecs.h"
#include "math3d.h"

namespace afterhours::npc_queue {

enum class Phase { NotInLine, Joining, Waiting, AtFront };

struct Step {
  Vec3 target{0.f, 0.f, 0.f};
  Phase phase = Phase::NotInLine;
  int index = -1;
  bool just_reached_front = false;
};

struct Line {
  Vec3 front{0.f, 0.f, 0.f};
  Vec3 direction{0.f, 0.f, 1.f}; // from the front toward the back
  float spacing = 0.8f;
  int capacity = 0;              // 0: unbounded
  float arrive_radius = 0.25f;

  std::deque<EntityID> members;

  [[nodiscard]] bool empty() const { return members.empty(); }
  [[nodiscard]] bool full() const {
    return capacity > 0 && static_cast<int>(members.size()) >= capacity;
  }
  [[nodiscard]] int index_of(EntityID id) const {
    for (size_t i = 0; i < members.size(); ++i)
      if (members[i] == id) return static_cast<int>(i);
    return -1;
  }
  [[nodiscard]] bool contains(EntityID id) const { return index_of(id) >= 0; }
  [[nodiscard]] std::optional<EntityID> at_front() const {
    return members.empty() ? std::nullopt
                           : std::optional<EntityID>(members.front());
  }

  std::optional<int> join(EntityID id) {
    if (const int existing = index_of(id); existing >= 0) return existing;
    if (full() || id < 0) return std::nullopt;
    members.push_back(id);
    return static_cast<int>(members.size()) - 1;
  }

  bool leave(EntityID id) {
    const int index = index_of(id);
    if (index < 0) return false;
    members.erase(members.begin() + index);
    if (announced_ == id) announced_ = -1;
    return true;
  }

  int prune(const std::function<bool(EntityID)> &alive) {
    int removed = 0;
    for (auto it = members.begin(); it != members.end();) {
      if (alive(*it)) {
        ++it;
        continue;
      }
      if (announced_ == *it) announced_ = -1;
      it = members.erase(it);
      removed++;
    }
    return removed;
  }

  [[nodiscard]] Vec3 slot_position(int index) const {
    Vec3 dir = vector3_normalize(direction);
    if (vector3_length_sqr(dir) == 0.f) dir = {0.f, 0.f, 1.f};
    return vector3_add(
        front, vector3_scale(dir, spacing * std::max(0, index)));
  }

  Step advance(EntityID id, Vec3 position) {
    Step step;
    step.index = index_of(id);
    if (step.index < 0)
      return step;
    step.target = slot_position(step.index);
    const bool arrived =
        vector3_distance(step.target, position) <= arrive_radius;
    if (step.index > 0) {
      step.phase = arrived ? Phase::Waiting : Phase::Joining;
      return step;
    }
    step.phase = arrived ? Phase::AtFront : Phase::Joining;
    if (arrived && announced_ != id) {
      announced_ = id;
      step.just_reached_front = true;
    }
    return step;
  }

  void clear() {
    members.clear();
    announced_ = -1;
  }

 private:
  EntityID announced_ = -1;
};

} // namespace afterhours::npc_queue
