#pragma once

// A line of NPCs, without an FSM.
//
// Register, bathroom, jukebox and pay systems all drive the same
// find -> join -> shuffle forward -> interact -> leave skeleton, and the
// state enum and transition legality around it are the game's identity.
// This is only the line: who is in it, where each slot is, who is at the
// front, and telling you that exactly once.
//
//   npc_queue::Line line{.front = {2, 0, 0}, .direction = {0, 0, 1},
//                        .spacing = 0.8f, .capacity = 6};
//   if (line.join(customer.id)) state = State::Queueing;
//   // per tick, per customer:
//   auto step = line.advance(customer.id, pos);
//   move_toward(step.target, dt);
//   if (step.just_reached_front) begin_serving(customer);
//   line.leave(customer.id);   // everyone behind shuffles up next tick

#include <cmath>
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
  // True on one tick only: the first where this member is at the front AND
  // has arrived. Reaching the front of an empty line from across the room
  // is not being served yet.
  bool just_reached_front = false;
};

struct Line {
  Vec3 front{0.f, 0.f, 0.f};
  Vec3 direction{0.f, 0.f, 1.f}; // from the front toward the back
  float spacing = 0.8f;
  int capacity = 0;              // 0: unbounded
  float arrive_radius = 0.25f;

  std::deque<EntityID> members;

  [[nodiscard]] size_t size() const { return members.size(); }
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

  // Idempotent for a member, refused when full: an AI that asks every tick
  // must not queue itself twice or lose its place.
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

  // Dead, despawned, or teleported-away members are the stuck-line bug:
  // the caller says who still exists, the line closes the gaps.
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
    const float length = std::sqrt(direction.x * direction.x +
                                   direction.y * direction.y +
                                   direction.z * direction.z);
    const Vec3 dir = length > 0.f
                         ? Vec3{direction.x / length, direction.y / length,
                                direction.z / length}
                         : Vec3{0.f, 0.f, 1.f};
    const float along = spacing * static_cast<float>(std::max(0, index));
    return {front.x + dir.x * along, front.y + dir.y * along,
            front.z + dir.z * along};
  }

  Step advance(EntityID id, Vec3 position) {
    Step step;
    step.index = index_of(id);
    if (step.index < 0)
      return step;
    step.target = slot_position(step.index);
    const Vec3 delta{step.target.x - position.x,
                     step.target.y - position.y,
                     step.target.z - position.z};
    const bool arrived =
        std::sqrt(delta.x * delta.x + delta.y * delta.y +
                  delta.z * delta.z) <= arrive_radius;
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
