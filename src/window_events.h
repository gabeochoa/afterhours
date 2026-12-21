#pragma once

#include "input_activity.h"

#include <cstddef>
#include <mutex>
#include <vector>

namespace afterhours::window_events {

enum class Type {
  Resized,
  ScaleChanged,
  Occluded,
  Revealed,
  Suspended,
  Resumed,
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
  float scale = 0.f;
};
inline State &state() {
  static State s;
  return s;
}
}

inline void push(Event e) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  if (e.type == Type::Occluded || e.type == Type::Suspended)
    s.occluded = true;
  if (e.type == Type::Revealed || e.type == Type::Resumed)
    s.occluded = false;
  if (e.scale > 0.f)
    s.scale = e.scale;
  s.pending.push_back(e);
  // Outside the lock would be tidier and is not available: the queue and the
  // generation have to move together, or a host sampling between them sees a
  // window event with the generation it already had.
  input_activity::note(input_activity::Bits::Window);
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
  s.scale = 0.f;
}

}
