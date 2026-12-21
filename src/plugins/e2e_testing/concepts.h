// E2E Testing Framework - Concepts
// Type constraints for input-related types
#pragma once

#include "../synthetic_input.h"

#include <concepts>

namespace afterhours {
namespace testing {

// HasPosition and Position moved below e2e with the injector (hanabi #172);
// these are the same types, not copies that could drift.
using synthetic_input::HasPosition;
using synthetic_input::Position;

/// Concept for mouse state with position and button state
template <typename T>
concept MouseStateLike = HasPosition<T> && requires(T t) {
  { t.left_down } -> std::convertible_to<bool>;
};

/// Concept for full mouse pointer state (UI-style)
template <typename T>
concept MousePointerStateLike = requires(T t) {
  { t.pos } -> HasPosition;
  { t.left_down } -> std::convertible_to<bool>;
  { t.just_pressed } -> std::convertible_to<bool>;
  { t.just_released } -> std::convertible_to<bool>;
};

} // namespace testing
} // namespace afterhours
