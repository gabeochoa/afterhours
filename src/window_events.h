#pragma once

#include "frame_loop.h"
#include "input_activity.h"

#include <cstddef>
#include <mutex>
#include <vector>

namespace afterhours::window_events {

// What the platform did to the window, queued for the app.
//
// A retained frame is only safe if the things that invalidate it are visible:
// an exposed, restored, resized or Retina-changed window left stale is the bug
// an idle app trades for its power saving, and comparing width and height
// catches exactly one of those. So the backends push all of them here, and
// pushing requests a frame in every mode -- an event that only woke an
// on-demand host left a capped one showing the old backing scale until its cap
// came due, and an app that has to remember to ask is an app that will not.
//
// What a platform cannot report, it does not invent. Metal has AppKit
// notifications for exposure, occlusion, backing and activation beside
// sokol's own focus and resize. Raylib polls focus, occlusion, resize and
// scale, and has no activation or exposure separate from those. Web and
// headless push what sokol gives them.

enum class Type {
  Resized,
  // The backing changed. `scale` is the new one, which may equal the old:
  // moving between two Retina displays changes the colour space and the
  // drawable without changing the ratio.
  ScaleChanged,
  Occluded,
  Revealed,
  Suspended,
  Resumed,
  // Key window, in AppKit's spelling. Sokol called this FOCUSED and the
  // backend kept it in a private bool, so an app could poll focus but never
  // be told it had moved.
  Focused,
  Unfocused,
  // The application, not the window: another app came forward, or this one
  // did. A window can keep key status through both.
  Activated,
  Deactivated,
  // Part of the window that was covered is showing again, or it changed
  // screen. The retained frame may not be what is on it.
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
    // Transitions, not repetitions. AppKit delivered didBecomeActive twice
    // in one launch probe, sokol and an observer can both see a restore, and
    // an app told twice that it took key status has to guess whether the
    // second one means something. Exposure and resize are not transitions
    // and always queue.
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
    // Inside the lock, so the queue and the generation move together: a host
    // sampling between them would see a window event with the generation it
    // already had.
    input_activity::note(input_activity::Bits::Window);
  }
  // Outside it, because the wake handler may draw, and the frame it draws
  // will take this queue.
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
