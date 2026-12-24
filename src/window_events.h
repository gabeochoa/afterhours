#pragma once

#include "frame_loop.h"
#include "input_activity.h"

#include <cstddef>
#include <mutex>
#include <vector>

namespace afterhours::window_events {

// Queued platform window events; push requests a frame in every mode.
// Platforms report only what they can (raylib: poll focus/occlusion/
// resize/scale; Metal adds AppKit exposure/backing/activation).

enum class Type {
  Resized,
  // Scale may equal old (colour space/drawable changed).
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
  bool active = true; // until the platform says otherwise
  float scale = 0.f;
};
inline State &state() {
  static State s;
  return s;
}
} // namespace detail

inline void push(Event e) {
  auto &s = detail::state();
  {
    std::lock_guard lock(s.mutex);
    // Transitions deduped; exposure/resize always queue.
    if ((e.type == Type::Focused && s.focused) ||
        (e.type == Type::Unfocused && !s.focused) ||
        (e.type == Type::Activated && s.active) ||
        (e.type == Type::Deactivated && !s.active) ||
        (e.type == Type::Occluded && s.occluded) ||
        (e.type == Type::Revealed && !s.occluded))
      return;
    if (e.type == Type::Occluded || e.type == Type::Suspended)
      s.occluded = true;
    if (e.type == Type::Revealed || e.type == Type::Resumed ||
        e.type == Type::Exposed)
      s.occluded = false;
    if (e.type == Type::Focused)
      s.focused = true;
    if (e.type == Type::Unfocused)
      s.focused = false;
    if (e.type == Type::Activated)
      s.active = true;
    if (e.type == Type::Deactivated)
      s.active = false;
    if (e.scale > 0.f)
      s.scale = e.scale;
    s.pending.push_back(e);
    // Under lock: queue+generation together.
    input_activity::note(input_activity::Bits::Window);
  }
  // Outside lock: wake handler may draw and take queue.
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

} // namespace afterhours::window_events
