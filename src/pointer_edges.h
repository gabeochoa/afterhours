#pragma once

// Pointer transitions as a queue, each at the point it happened.
//
// The backend used to record that a button went down and where the pointer
// is now, and by the time a frame read those two facts they did not
// describe the same moment. A press that landed during a slow frame was
// hit-tested wherever the hand had already dragged to, hundreds of points
// from the tab it pressed, so nothing recorded a candidate and the gesture
// dragged air -- worse exactly when dragging already feels worst. A tap
// that started and ended between rendered frames was worse still: the UI
// derives its edges from the button's level, the level never read down, and
// the button did nothing. Scroll had the same shape, deltas accumulating
// with no point, so a wheel that started over one pane was delivered
// wherever the pointer was when the frame ran.
//
// One queue closes all of it, since a tap between frames is just two
// entries. It lives below the backends, the input plugin and the UI because
// all three need it and none of them may include the others: a backend
// pushes the event it was handed, input:: converts points into content
// space, and the UI presents at most one transition per button per rendered
// frame, at that transition's point.
//
// Points here are the producer's: logical window space from a backend,
// content space from the test injector, which is why each entry says which.
// Converting at push time would need the letterbox, and a backend cannot
// see it.
//
// Bounded, because a queue an app never drains must not be a leak. The bound
// is generous and counted: dropping a transition silently would recreate
// the bug this exists to fix, in a form nobody could see.

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <vector>

namespace afterhours::pointer {

inline constexpr int kButtons = 3;
inline constexpr std::size_t kMaxQueuedEdges = 256;
inline constexpr std::size_t kMaxQueuedScrolls = 256;

struct Edge {
  int button = 0; // 0 left, 1 right, 2 middle, as everywhere else here
  bool down = false;
  float x = 0.f;
  float y = 0.f;
  // input::KeyChord's bits: shift 1, ctrl 2, alt 4, super 8. The modifiers
  // the event carried, not the ones held when a frame finally reads it --
  // a Shift-click whose Shift was let go during a slow frame is still one.
  std::uint8_t modifiers = 0;
  double time_s = 0.0; // steady clock, when the event arrived
  bool content_space = false;
};

struct Scroll {
  float dx = 0.f;
  float dy = 0.f;
  float x = 0.f;
  float y = 0.f;
  bool precise = false;
  std::uint8_t modifiers = 0;
  double time_s = 0.0;
  bool content_space = false;
};

inline double now_s() {
  return std::chrono::duration<double>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

namespace detail {
struct State {
  std::mutex mutex;
  std::deque<Edge> edges;
  std::deque<Scroll> scrolls;
  std::uint64_t dropped_edges = 0;
  std::uint64_t dropped_scrolls = 0;
};
inline State &state() {
  static State s;
  return s;
}
} // namespace detail

inline void push_edge(Edge edge) {
  if (edge.button < 0 || edge.button >= kButtons)
    return;
  if (edge.time_s == 0.0)
    edge.time_s = now_s();
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  if (s.edges.size() >= kMaxQueuedEdges) {
    ++s.dropped_edges;
    return;
  }
  s.edges.push_back(edge);
}

inline void push_scroll(Scroll scroll) {
  if (scroll.dx == 0.f && scroll.dy == 0.f)
    return;
  if (scroll.time_s == 0.0)
    scroll.time_s = now_s();
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  if (s.scrolls.size() >= kMaxQueuedScrolls) {
    ++s.dropped_scrolls;
    return;
  }
  s.scrolls.push_back(scroll);
}

/// What is waiting, without taking it. The UI presents from the same queue,
/// so a reader that drained it to look would take the click away.
inline std::vector<Edge> pending_edges() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return {s.edges.begin(), s.edges.end()};
}
inline std::vector<Scroll> pending_scrolls() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return {s.scrolls.begin(), s.scrolls.end()};
}

/// Every waiting transition, for an app with no UI presenting them.
inline std::vector<Edge> take_edges() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  std::vector<Edge> out(s.edges.begin(), s.edges.end());
  s.edges.clear();
  return out;
}

inline bool has_pending_edges() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return !s.edges.empty();
}

/// Scroll is a frame's, like the accumulated delta it sits beside: a wheel
/// nobody read this frame is not delivered next frame at a point the hand
/// has left. Edges are not cleared here, which is the whole point of them.
inline void clear_scrolls() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.scrolls.clear();
}

inline void clear_all() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.edges.clear();
  s.scrolls.clear();
}

inline std::uint64_t dropped_edges() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.dropped_edges;
}
inline std::uint64_t dropped_scrolls() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.dropped_scrolls;
}

struct Presented {
  std::array<bool, kButtons> down{};
  std::array<std::optional<Edge>, kButtons> edge{};
  // The transition whose point this frame shows. One pointer can only be in
  // one place, and the left button's edge is the one a drag is made of, so
  // it wins where two land together.
  std::optional<Edge> point;
  bool more_pending = false;
};

/// Release at most one transition per button into a frame that is going to
/// render.
///
/// A tap becomes a press frame followed by a release frame, an ordinary
/// click is unchanged because its one transition presents in the frame it
/// arrived in, and a drag keeps every level it had. `physical` is the
/// fallback for a button with nothing queued: a backend with no event queue
/// (raylib, whose GLFW callbacks it does not expose), injected levels, and
/// a release a menu took so the backend never saw it. A queued transition
/// that repeats the level already presented is not a transition and is
/// stepped over rather than spending a frame on it.
inline Presented present(const std::array<bool, kButtons> &presented_down,
                         const std::array<bool, kButtons> &physical) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  Presented out;
  out.down = presented_down;
  for (int button = 0; button < kButtons; ++button) {
    bool took = false;
    while (true) {
      auto it = s.edges.begin();
      while (it != s.edges.end() && it->button != button)
        ++it;
      if (it == s.edges.end())
        break;
      const Edge next = *it;
      s.edges.erase(it);
      if (next.down == presented_down[button])
        continue; // a level repeated, not a transition
      out.down[button] = next.down;
      out.edge[button] = next;
      took = true;
      break;
    }
    if (!took)
      out.down[button] = physical[button];
  }
  for (int button = 0; button < kButtons; ++button)
    if (out.edge[button] && !out.point)
      out.point = out.edge[button];
  out.more_pending = !s.edges.empty();
  return out;
}

} // namespace afterhours::pointer
