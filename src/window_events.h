#pragma once

#include <mutex>
#include <vector>

namespace afterhours {

// The OS light/dark appearance. The enum lives here rather than in
// plugins/appearance.h because an appearance change travels as a window
// event, and appearance.h already depends on this queue to push one; the
// other way round would be a cycle. plugins/appearance.h has the query and
// the observer, and including it still gets this name.
namespace os {
enum struct Appearance { Light, Dark, Unknown };
} // namespace os

namespace window_events {

enum class Type {
  Resized,
  ScaleChanged,
  Occluded,
  Revealed,
  Suspended,
  Resumed,
  // The OS switched light/dark. Carries `appearance` and no geometry: the
  // change is the whole desktop's, not one window's, so width/height/scale
  // stay zero the way they do for Suspended. Nothing pushes this until an
  // app asks for it with os::install_appearance_observer().
  AppearanceChanged,
};

struct Event {
  Type type;
  int width = 0;
  int height = 0;
  float scale = 0.f;
  // Last on purpose, so the positional {type, width, height, scale} the
  // backends already write keeps meaning what it meant.
  os::Appearance appearance = os::Appearance::Unknown;
};

namespace detail {
struct State {
  std::mutex mutex;
  std::vector<Event> pending;
  bool occluded = false;
  float scale = 0.f;
  os::Appearance appearance = os::Appearance::Unknown;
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
  if (e.type == Type::AppearanceChanged &&
      e.appearance != os::Appearance::Unknown)
    s.appearance = e.appearance;
  s.pending.push_back(e);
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

// What the last AppearanceChanged reported, for a frame that would rather
// poll than drain. Unknown until an event lands, which is not a claim about
// the desktop: os::appearance() is the query, and this is only the queue's
// memory of the flips it has seen.
inline os::Appearance last_appearance() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.appearance;
}

inline void clear() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.pending.clear();
  s.occluded = false;
  s.scale = 0.f;
  s.appearance = os::Appearance::Unknown;
}

} // namespace window_events
} // namespace afterhours
