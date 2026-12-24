#pragma once

// Same-step live-resize switch and counts, shared by backend, window code
// and tests. Environment wins so a gate can control a shipped binary.
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <optional>
#include <string>

namespace afterhours::live_resize {

inline constexpr const char *kSyncDrawEnv = "AFTERHOURS_LIVE_RESIZE_SYNC_DRAW";

namespace detail {
inline std::atomic<bool> configured{true};
inline std::atomic<int> draws{0}, suppressed{0};
} // namespace detail

// Unreadable is no opinion, never a guess; read on every ask.
inline std::optional<bool> sync_draw_env_override() {
  const char *raw = std::getenv(kSyncDrawEnv);
  if (!raw)
    return std::nullopt;
  std::string value;
  for (const char *p = raw; *p; ++p) {
    if (*p == ' ' || *p == '\t')
      continue;
    value += static_cast<char>(std::tolower(static_cast<unsigned char>(*p)));
  }
  if (value == "1" || value == "true" || value == "yes" || value == "on")
    return true;
  if (value == "0" || value == "false" || value == "no" || value == "off")
    return false;
  return std::nullopt;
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

namespace detail {
inline void note_sync_draw() {
  draws.fetch_add(1, std::memory_order_relaxed);
}
inline void note_sync_draw_suppressed() {
  suppressed.fetch_add(1, std::memory_order_relaxed);
}
} // namespace detail

} // namespace afterhours::live_resize
