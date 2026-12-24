#pragma once

#include <optional>
#include <span>

namespace afterhours::interaction {

// Distance is caller-measured (XZ, XY, a trigger test); this only picks.
template <typename T> struct Candidate {
  T target;
  float distance = 0.f;
  float radius = 0.f;
  int priority = 0;   // higher wins, however far inside its radius it is
  int tiebreak = 0;   // lower wins an exact tie; use an entity id
  bool enabled = true;
};

// Inclusive radius, then priority, distance, tiebreak, input order.
template <typename T>
[[nodiscard]] std::optional<Candidate<T>>
choose(std::span<const Candidate<T>> candidates) {
  std::optional<Candidate<T>> best;
  for (const auto &candidate : candidates) {
    // !(d <= r) also rejects NaN.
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

}
