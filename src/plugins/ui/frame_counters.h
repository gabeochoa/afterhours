#pragma once

#include <cstddef>

namespace afterhours {
namespace ui {

// Widgets of work per frame, charged where it happens (not survivors).
// built=init_component (raw excluded); laid_out=rect bounds, repeats
// charged; drawn=reached painting (imm clip-culls, batched collects).
// Process-wide (AutoLayout has no context; contexts share). Begin
// archives into last_frame_counters(); manual hosts reset themselves.
struct FrameCounters {
  std::size_t built = 0;
  std::size_t laid_out = 0;
  std::size_t drawn = 0;
};

namespace detail {
// Inline: no per-widget static guard.
inline FrameCounters current_counters;
inline FrameCounters archived_counters;
} // namespace detail

inline FrameCounters frame_counters() {
  return detail::current_counters;
}

inline FrameCounters last_frame_counters() {
  return detail::archived_counters;
}

inline void reset_frame_counters() {
  detail::archived_counters = detail::current_counters;
  detail::current_counters = FrameCounters{};
}

} // namespace ui
} // namespace afterhours
