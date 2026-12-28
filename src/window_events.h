#pragma once

#include "frame_loop.h"
#include "input_activity.h"

#include <cstddef>
#include <mutex>
#include <vector>

namespace afterhours::window_events {

// Push requests frame; platforms report only what they can.

enum class Type {
  Resized,
  // Scale may equal old.
  ScaleChanged,
  Occluded,
  Revealed,
  Suspended,
  Resumed,
  Focused,
  Unfocused,
  Activated,
  Deactivated,
  Exposed,
};

struct Event {
  Type type;
  int width = 0;
  int height = 0;
  float scale = 0.f;
};

namespace detail {
struct State {
  std::mutex mutex;
  std::vector<Event> pending;
  bool occluded = false;
  bool focused = false;
  bool active = true;
  float scale = 0.f;
};
inline State &state() {
  static State s;
  return s;
}
}

inline void push(Event e) {
  auto &s = detail::state();
  {
    std::lock_guard lock(s.mutex);
    // Transitions deduped; exposure/resize queue.
    const auto transition = [](bool &level, bool value) {
      const bool changed = level != value;
      level = value;
      return changed;
    };
    switch (e.type) {
    case Type::Focused: if (!transition(s.focused, true)) return; break;
    case Type::Unfocused: if (!transition(s.focused, false)) return; break;
    case Type::Activated: if (!transition(s.active, true)) return; break;
    case Type::Deactivated: if (!transition(s.active, false)) return; break;
    case Type::Occluded: if (!transition(s.occluded, true)) return; break;
    case Type::Revealed: if (!transition(s.occluded, false)) return; break;
    case Type::Suspended: s.occluded = true; break;
    case Type::Resumed:
    case Type::Exposed: s.occluded = false; break;
    default: break;
    }
    if (e.scale > 0.f)
      s.scale = e.scale;
    s.pending.push_back(e);
    // Under lock: queue+generation together.
    input_activity::note(input_activity::Bits::Window);
  }
  // Outside lock: wake may take queue.
  frame_loop::request_frame(frame_loop::FrameReason::Window);
}

// Whether anything is waiting, without taking it. A host deciding whether to
// run a frame must not drain the queue the frame is going to read.
inline std::size_t pending_count() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.pending.size();
}

inline std::vector<Event> take() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  std::vector<Event> out;
  out.swap(s.pending);
  return out;
}

inline bool occluded() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.occluded;
}

inline bool focused() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.focused;
}

inline bool app_active() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.active;
}

inline float last_scale() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.scale;
}

inline void clear() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.pending.clear();
  s.occluded = false;
  s.focused = false;
  s.active = true;
  s.scale = 0.f;
}

}
