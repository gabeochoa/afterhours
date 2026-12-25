#pragma once

#include <cstddef>

namespace afterhours {
namespace ui {

// Work, not survivors; process-wide, Begin archives.
struct FrameCounters {
  std::size_t built = 0;
  std::size_t laid_out = 0;
  std::size_t drawn = 0;
};

namespace detail {
inline FrameCounters current_counters;
inline FrameCounters archived_counters;
}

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

}
}
