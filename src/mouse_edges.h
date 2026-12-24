#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <mutex>

namespace afterhours {

// One frame clock and one set of mouse press edges, shared by the
// graphics API and the input plugin. It lives below both because
// raylib's IsMouseButtonPressed is broken on macOS (glfwSwapBuffers
// pumps Cocoa events before PollInputEvents copies current to
// previous), and a fix that only covered input:: would leave
// graphics::is_mouse_button_pressed eating presses.
//
// A frame ends when the app calls graphics::end_frame() or
// graphics::end_drawing(), whichever its loop uses. That boundary is
// what lets two SystemManagers, a fixed tick, a reader that runs
// before InputSystem, and a manual tick_all loop all see the same
// edge: the first reader of a frame samples the buttons, and nobody
// resamples until the next boundary. Apps that never call either
// boundary keep the older behaviour, where each SystemManager::run
// is a frame of its own.
namespace mouse_edges {

inline constexpr int MAX_MOUSE_BUTTONS = 8;

class MouseButtonEdgeState {
 public:
  void sample(const std::uint64_t frame,
              const std::array<bool, MAX_MOUSE_BUTTONS> &down) {
    if (has_sample_for(frame))
      return;
    previous_ = current_;
    current_ = down;
    sampled_frame_ = frame;
    sampled_ = true;
  }

  bool has_sample_for(const std::uint64_t frame) const {
    return sampled_ && frame == sampled_frame_;
  }

  bool pressed(const std::uint64_t frame, const int button) const {
    if (!has_sample_for(frame))
      return false;
    if (button < 0 || button >= MAX_MOUSE_BUTTONS)
      return false;
    const auto index = static_cast<std::size_t>(button);
    return current_[index] && !previous_[index];
  }

  bool down(const int button) const {
    if (button < 0 || button >= MAX_MOUSE_BUTTONS)
      return false;
    return current_[static_cast<std::size_t>(button)];
  }

  std::uint64_t sampled_frame() const { return sampled_frame_; }

  void reset() {
    current_.fill(false);
    previous_.fill(false);
    sampled_frame_ = 0;
    sampled_ = false;
  }

  // Forget any edge and treat `down` as both sides of this frame, so
  // the next reader can't lazily recreate the press that was cleared.
  void reset_to(const std::uint64_t frame,
                const std::array<bool, MAX_MOUSE_BUTTONS> &down) {
    current_ = down;
    previous_ = down;
    sampled_frame_ = frame;
    sampled_ = true;
  }

 private:
  std::array<bool, MAX_MOUSE_BUTTONS> current_{};
  std::array<bool, MAX_MOUSE_BUTTONS> previous_{};
  std::uint64_t sampled_frame_ = 0;
  bool sampled_ = false;
};

namespace detail {
struct Clock {
  std::uint64_t frame = 0;
  bool closed = false;
  bool boundary_seen = false;
};
inline Clock &clock() {
  static Clock c;
  return c;
}
// SystemManager::run opens a frame, and worlds run managers on their
// own threads, so the clock needs a lock even though the button state
// below stays single-threaded with the rest of input. These calls
// happen per run, not per entity.
inline std::mutex &clock_mutex() {
  static std::mutex m;
  return m;
}
inline MouseButtonEdgeState &state() {
  static MouseButtonEdgeState s;
  return s;
}
} // namespace detail

// The frame readers are in, opening a new one if a boundary closed
// the last.
inline std::uint64_t frame() {
  std::lock_guard<std::mutex> lock(detail::clock_mutex());
  auto &c = detail::clock();
  if (c.closed) {
    ++c.frame;
    c.closed = false;
  }
  return c.frame;
}

// graphics::end_frame() and end_drawing() call this. Calling both in
// one loop is fine, since the second boundary closes an already
// closed frame and no reader runs in between.
inline void close_frame() {
  std::lock_guard<std::mutex> lock(detail::clock_mutex());
  auto &c = detail::clock();
  c.boundary_seen = true;
  c.closed = true;
}

// SystemManager::run calls this before any system ticks. Once an app
// has shown us a real boundary, runs don't advance the frame on their
// own, so a second manager in the same frame still sees the press.
inline void begin_run() {
  std::lock_guard<std::mutex> lock(detail::clock_mutex());
  auto &c = detail::clock();
  if (c.closed) {
    ++c.frame;
    c.closed = false;
  } else if (!c.boundary_seen) {
    ++c.frame;
  }
}

// Drivers with their own clock can move it forward. It never rewinds,
// so a stale stamp can't drag the frame behind a sample.
inline void advance_to(const std::uint64_t next) {
  std::lock_guard<std::mutex> lock(detail::clock_mutex());
  auto &c = detail::clock();
  if (next > c.frame) {
    c.frame = next;
    c.closed = false;
  }
}

inline MouseButtonEdgeState &state() { return detail::state(); }

// Sample once for the current frame, whoever asks first. `down_of`
// reports one button's hardware state.
template <typename DownOf> inline void ensure_sampled(DownOf &&down_of) {
  const std::uint64_t current = frame();
  if (state().has_sample_for(current))
    return;
  std::array<bool, MAX_MOUSE_BUTTONS> down{};
  for (int button = 0; button < MAX_MOUSE_BUTTONS; ++button)
    down[static_cast<std::size_t>(button)] = down_of(button);
  state().sample(current, down);
}

template <typename DownOf>
inline bool pressed(const int button, DownOf &&down_of) {
  ensure_sampled(down_of);
  return state().pressed(frame(), button);
}

template <typename DownOf> inline void reset(DownOf &&down_of) {
  std::array<bool, MAX_MOUSE_BUTTONS> down{};
  for (int button = 0; button < MAX_MOUSE_BUTTONS; ++button)
    down[static_cast<std::size_t>(button)] = down_of(button);
  state().reset_to(frame(), down);
}

} // namespace mouse_edges
} // namespace afterhours
