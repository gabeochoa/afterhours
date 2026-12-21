#pragma once

// The switch for the same-step live-resize draw (macOS, sokol/Metal).
//
// backends/sokol/window_macos.h draws a frame inside windowDidResize: while
// the person is dragging a corner, so the content the window shows is the
// size the window already is instead of the size it was a display link ago.
// That draw used to be unconditional, which left a consumer's resize gate
// with no way to plant its negative control: the gate had proved itself by
// running the same drive with the sync draw off and requiring red, and a
// gate that cannot go red is a claim, not a check.
//
// Two ways to turn it off, because the two callers are different people:
//
//   RunConfig::live_resize_sync_draw = false   the app, in code
//   AFTERHOURS_LIVE_RESIZE_SYNC_DRAW=0         a gate driving a shipped binary
//
// The environment wins when it parses, since the gate is the one that has
// to beat whatever the app configured, and it is read on every ask rather
// than cached at startup so a harness that sets it after launch still gets
// the arm it asked for. A value that does not parse is ignored rather than
// guessed at -- sync_draw_env_override() says what was understood, so a
// gate can assert its own spelling landed before it believes a red run.
//
// The counts are here rather than in the Objective-C++ translation unit so
// both the backend and the window code see one copy, and so a test can read
// them without a window. Suppressed is counted separately from drawn for
// the same reason the switch exists: "no sync draws" also describes a drag
// that never happened, and the negative control has to tell those apart.
//
// Nothing here installs anything. Off macOS, and on backends with no
// same-step draw, the switch is inert and both counts stay zero.

#include <atomic>
#include <cctype>
#include <cstdlib>
#include <optional>
#include <string>

namespace afterhours::live_resize {

inline constexpr const char *kSyncDrawEnv = "AFTERHOURS_LIVE_RESIZE_SYNC_DRAW";

namespace detail {
inline std::atomic<bool> &configured() {
  static std::atomic<bool> s{true};
  return s;
}
inline std::atomic<int> &draws() {
  static std::atomic<int> s{0};
  return s;
}
inline std::atomic<int> &suppressed() {
  static std::atomic<int> s{0};
  return s;
}
} // namespace detail

/// What the environment asked for, if it asked for anything readable.
/// `1/true/yes/on` and `0/false/no/off`, case-insensitive, surrounding
/// blanks forgiven. Anything else -- including empty -- is no opinion.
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

/// The app's own setting. RunConfig writes this at run(); a test may move
/// it directly. The environment still wins over it.
inline void set_sync_draw_enabled(bool enabled) {
  detail::configured().store(enabled, std::memory_order_relaxed);
}
inline bool sync_draw_configured() {
  return detail::configured().load(std::memory_order_relaxed);
}

/// The answer the resize handler acts on.
inline bool sync_draw_enabled() {
  if (const auto env = sync_draw_env_override())
    return *env;
  return sync_draw_configured();
}

/// Same-step draws actually made, and live-resize steps that would have
/// drawn and were turned away by the switch. A step refused for any other
/// reason (not live, a size already pending, a draw already running) is
/// neither: the switch is only asked once the draw would otherwise happen.
inline int sync_draw_count() {
  return detail::draws().load(std::memory_order_relaxed);
}
inline int sync_draw_suppressed_count() {
  return detail::suppressed().load(std::memory_order_relaxed);
}

namespace detail {
inline void note_sync_draw() {
  draws().fetch_add(1, std::memory_order_relaxed);
}
inline void note_sync_draw_suppressed() {
  suppressed().fetch_add(1, std::memory_order_relaxed);
}
} // namespace detail

} // namespace afterhours::live_resize
