#pragma once

#include <optional>
#include <span>

namespace afterhours::interaction {

// Distance arrives measured, since games disagree: flat XZ in a 3D world,
// XY on a plane, a trigger volume's own test. This header only picks.
template <typename T> struct Candidate {
  T target;
  float distance = 0.f;
  float radius = 0.f;
  int priority = 0;   // higher wins, however far inside its radius it is
  int tiebreak = 0;   // lower wins an exact tie; use an entity id
  bool enabled = true;
};

// One candidate or none. Radius is inclusive, then priority, then
// distance, then tiebreak, then input order, so a shuffled scan of the
// same targets still picks the same one when ids break the ties.
template <typename T>
[[nodiscard]] std::optional<Candidate<T>>
choose(std::span<const Candidate<T>> candidates) {
  std::optional<Candidate<T>> best;
  for (const auto &candidate : candidates) {
    // Also rejects NaN, which compares false both ways.
    if (!candidate.enabled || candidate.distance < 0.f ||
        !(candidate.distance <= candidate.radius))
      continue;
    if (!best || candidate.priority > best->priority ||
        (candidate.priority == best->priority &&
         (candidate.distance < best->distance ||
          (candidate.distance == best->distance &&
           candidate.tiebreak < best->tiebreak))))
      best = candidate;
  }
  return best;
}

} // namespace afterhours::interaction
