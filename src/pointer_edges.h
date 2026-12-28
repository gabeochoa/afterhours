#pragma once

// Bounded queues; points carry their space, drops are counted.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <vector>

namespace afterhours::pointer {

inline constexpr int BUTTONS = 3;
inline constexpr std::size_t MAX_QUEUED_EDGES = 256;
inline constexpr std::size_t MAX_QUEUED_SCROLLS = 256;

struct Edge {
  int button = 0; // 0 left, 1 right, 2 middle, as everywhere else here
  bool down = false;
  float x = 0.f;
  float y = 0.f;
  std::uint8_t modifiers = 0; // KeyChord bits, as the event carried them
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
  if (edge.button < 0 || edge.button >= BUTTONS)
    return;
  if (edge.time_s == 0.0)
    edge.time_s = now_s();
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  if (s.edges.size() >= MAX_QUEUED_EDGES) {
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
  if (s.scrolls.size() >= MAX_QUEUED_SCROLLS) {
    ++s.dropped_scrolls;
    return;
  }
  s.scrolls.push_back(scroll);
}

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

inline std::vector<Edge> take_edges() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  std::vector<Edge> out(s.edges.begin(), s.edges.end());
  s.edges.clear();
  return out;
}

// Scroll expires with its frame; edges don't.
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
  std::array<bool, BUTTONS> down{};
  std::optional<Edge> point; // left edge wins: a drag is made of it
  bool more_pending = false;
};

// At most one transition per button; physical levels fill an empty queue.
inline Presented present(const std::array<bool, BUTTONS> &presented_down,
                         const std::array<bool, BUTTONS> &physical) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  Presented out;
  out.down = presented_down;
  for (int button = 0; button < BUTTONS; ++button) {
    bool took = false;
    while (true) {
      auto it = std::find_if(s.edges.begin(), s.edges.end(),
                             [&](const Edge &e) { return e.button == button; });
      if (it == s.edges.end())
        break;
      const Edge next = *it;
      s.edges.erase(it);
      if (next.down == presented_down[button])
        continue; // a level repeated, not a transition
      out.down[button] = next.down;
      if (!out.point)
        out.point = next;
      took = true;
      break;
    }
    if (!took)
      out.down[button] = physical[button];
  }
  out.more_pending = !s.edges.empty();
  return out;
}

} // namespace afterhours::pointer
