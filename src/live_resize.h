#pragma once

// Environment wins so a gate can control a shipped binary.
#include <atomic>
#include <cstdlib>
#include <optional>
#include "tunable.h"

namespace afterhours::live_resize {

inline constexpr const char *SYNC_DRAW_ENV = "AFTERHOURS_LIVE_RESIZE_SYNC_DRAW";

namespace detail {
inline std::atomic<bool> configured{true};
inline std::atomic<int> draws{0}, suppressed{0};
} // namespace detail

// Unreadable is no opinion, never a guess; read on every ask.
inline std::optional<bool> sync_draw_env_override() {
  const char *raw = std::getenv(SYNC_DRAW_ENV);
  bool value = false;
  if (!raw || !developer::tunable_detail::parse_value<bool>(raw, value))
    return std::nullopt;
  return value;
}

inline void set_sync_draw_enabled(bool enabled) {
  detail::configured.store(enabled, std::memory_order_relaxed);
}
inline bool sync_draw_configured() {
  return detail::configured.load(std::memory_order_relaxed);
}

inline bool sync_draw_enabled() {
  return sync_draw_env_override().value_or(sync_draw_configured());
}

inline int sync_draw_count() {
  return detail::draws.load(std::memory_order_relaxed);
}
inline int sync_draw_suppressed_count() {
  return detail::suppressed.load(std::memory_order_relaxed);
}

} // namespace afterhours::live_resize
