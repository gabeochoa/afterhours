// E2E Testing Framework - High-level Input Queue
// Frame-aware input queue with backend wrapping
#pragma once

#include "input_injector.h"

#include <queue>
#include <string_view>
#include <vector>

namespace afterhours {
namespace testing {
namespace test_input {

struct KeyPress {
  int key = 0;
  bool is_char = false;
  int char_value = 0;
};

namespace detail {
inline bool e2e_running = false;
inline std::queue<KeyPress> key_queue;
inline bool test_mode = false;
inline bool key_consumed = false;
inline bool char_consumed = false;
} // namespace detail

// Press a key for one frame.
//
// Routed through the injector, not the queue: the queue's `key_consumed` latch
// is global and lets exactly ONE caller per frame see a key, while
// InputSystem polls each action three times per gamepad id. So a queued key
// worked in a minimal example and silently vanished in a real app the moment a
// second binding, a hotkey, or a controller existed. consume_press is
// explicitly multi-reader. The queue stays for push_char, where FIFO order is
// the point.
inline void push_key(int key) {
  input_injector::set_key_down(key);
  input_injector::set_key_up(key);
}

// Queue a Unicode codepoint
inline void push_char(int codepoint) {
  KeyPress kp;
  kp.is_char = true;
  kp.char_value = codepoint;
  detail::key_queue.push(kp);
}

inline bool push_text(std::string_view text) {
  std::vector<int> codepoints;
  for (size_t i = 0; i < text.size();) {
    const auto lead = static_cast<unsigned char>(text[i]);
    const int len = lead < 0x80 ? 1
                    : (lead & 0xE0) == 0xC0 ? 2
                    : (lead & 0xF0) == 0xE0 ? 3
                    : (lead & 0xF8) == 0xF0 ? 4
                                            : 0;
    if (len == 0 || i + len > text.size())
      return false;
    int cp = len == 1 ? lead : lead & (0x7F >> len);
    for (int k = 1; k < len; ++k) {
      const auto b = static_cast<unsigned char>(text[i + k]);
      if ((b & 0xC0) != 0x80)
        return false;
      cp = (cp << 6) | (b & 0x3F);
    }
    constexpr int min_for_len[] = {0, 0, 0x80, 0x800, 0x10000};
    if (cp < min_for_len[len] || cp > 0x10FFFF ||
        (cp >= 0xD800 && cp <= 0xDFFF))
      return false;
    codepoints.push_back(cp);
    i += len;
  }
  for (int cp : codepoints)
    push_char(cp);
  return true;
}

// Clear input queue
inline void clear_queue() {
  while (!detail::key_queue.empty())
    detail::key_queue.pop();
}

// Set mouse position
inline void set_mouse_position(float x, float y) {
  input_injector::set_mouse_position(x, y);
}

// Set mouse position from any HasPosition type
template <HasPosition T> inline void set_mouse_position(const T &pos) {
  set_mouse_position(static_cast<float>(pos.x), static_cast<float>(pos.y));
}

// Simulate mouse press (auto-releases once the press grace expires)
inline void simulate_mouse_press() {
  input_injector::press_mouse_button(0, true);
}

// Simulate mouse release, at once and whatever the grace had left
inline void simulate_mouse_release() {
  input_injector::set_mouse_button_down(0, false);
}

// Click at position (press + release on next frame)
inline void simulate_click(float x, float y) {
  set_mouse_position(x, y);
  simulate_mouse_press();
}

// Hold or release a button across as many frames as the test needs: one
// press edge, a level that survives every reset, one release edge. The
// left button didn't have this, so rockbottom's control tests cleared
// the injector's internal auto-release flag by hand to hold the mouse
// down for two seconds. A press nobody read survives one reset, the same
// grace a click gets, and releasing a button that's up is no edge.
inline void set_left_button_down(bool down) {
  input_injector::set_mouse_button_down(0, down);
}
inline void set_right_button_down(bool down) {
  input_injector::set_mouse_button_down(1, down);
}
inline void set_middle_button_down(bool down) {
  input_injector::set_mouse_button_down(2, down);
}

// Inject a wheel turn at this layer rather than reaching through to the
// injector. Every reader in the frame that reads it sees the same value;
// a turn nobody read survives one reset and dies at the next.
inline void simulate_mouse_wheel(
    float dx, float dy, WheelDeltaKind kind = WheelDeltaKind::Notched) {
  input_injector::set_mouse_wheel(dx, dy, kind);
}

// The injected mouse as it stands. A peek, so reading it doesn't spend a
// press grace or consume the wheel.
inline input_injector::MouseSnapshot injected_mouse_state() {
  return input_injector::peek_mouse_state();
}

// Secondary click. Held for one frame then released by reset_frame, same as
// the left button, so the UI sees a clean down-then-up transition.
inline void simulate_right_click(float x, float y) {
  set_mouse_position(x, y);
  input_injector::press_mouse_button(1, true);
}

inline void simulate_right_press(float x, float y) {
  set_mouse_position(x, y);
  input_injector::set_mouse_button_down(1, true);
}

inline void simulate_right_release() {
  input_injector::set_mouse_button_down(1, false);
}

// Middle click. Same one-frame hold and auto-release as the other two.
inline void simulate_middle_click(float x, float y) {
  set_mouse_position(x, y);
  input_injector::press_mouse_button(2, true);
}

// Reset per-frame state
inline void reset_frame() {
  detail::key_consumed = false;
  detail::char_consumed = false;

  auto &m = input_injector::detail::mouse;
  static constexpr const char *button_names[3] = {
      "left mouse button", "right mouse button", "middle mouse button"};
  struct ButtonFrame {
    int press_frames;
    bool press_seen;
    bool press_edge;
  };
  ButtonFrame frames[3];
  for (int button = 0; button < 3; ++button) {
    frames[button] = {m.press_frames[button], m.press_read_flag(button),
                      m.pressed_flag(button)};
    if (m.pressed_flag(button) && !frames[button].press_seen &&
        !(frames[button].press_frames > 0 && m.down_flag(button)))
      input_injector::detail::note_unread_press(button_names[button]);
    m.press_read_flag(button) = false;
  }

  // Clears every just_pressed/just_released unconditionally
  input_injector::reset_frame();

  // Each button settles its own grace. A press survives one reset only if
  // nothing read it -- the window exists for readers that run before the
  // injecting command, and holding it open past an actual read made one
  // `click` fire a cycling handler twice. Once the grace ends, a button
  // that asked to auto-release lets go with its own release edge, while
  // a held button simply stays down. Sharing any of this across buttons
  // is how a left click used to resurrect the previous right press.
  for (int button = 0; button < 3; ++button) {
    if (frames[button].press_frames > 0 && m.down_flag(button)) {
      m.press_frames[button] = frames[button].press_frames - 1;
      m.pressed_flag(button) =
          frames[button].press_edge && !frames[button].press_seen;
    } else if (m.auto_release[button] && m.down_flag(button)) {
      m.released_flag(button) = true;
      m.down_flag(button) = false;
      m.auto_release[button] = false;
      m.press_frames[button] = 0;
    }
  }
}

// Clear all test input state
inline void reset_all() {
  clear_queue();
  input_injector::reset_all();
}

// Convenience helpers (use keys:: constants)
inline void simulate_tab() { push_key(keys::TAB); }
inline void simulate_enter() { push_key(keys::ENTER); }
inline void simulate_escape() { push_key(keys::ESCAPE); }
inline void simulate_backspace() { push_key(keys::BACKSPACE); }
inline void simulate_arrow_left() { push_key(keys::LEFT); }
inline void simulate_arrow_right() { push_key(keys::RIGHT); }
inline void simulate_arrow_up() { push_key(keys::UP); }
inline void simulate_arrow_down() { push_key(keys::DOWN); }

// Check if key pressed (wraps backend call)
template <typename BackendFn>
inline bool is_key_pressed(int key, BackendFn backend_fn) {
  if (input_injector::consume_press(key))
    return true;

  if (detail::test_mode) {
    if (detail::key_queue.empty() || detail::key_consumed) {
      return false;
    }
    if (!detail::key_queue.front().is_char &&
        detail::key_queue.front().key == key) {
      detail::key_queue.pop();
      detail::key_consumed = true;
      return true;
    }
    return false;
  }

  return backend_fn(key);
}

template <typename BackendFn>
inline bool peek_key_down(int key, BackendFn backend_fn) {
  if (input_injector::peek_key_down(key))
    return true;
  if (detail::test_mode)
    return !detail::key_queue.empty() && !detail::key_queue.front().is_char &&
           detail::key_queue.front().key == key;
  return backend_fn(key);
}

// Check if key is down (wraps backend call)
template <typename BackendFn>
inline bool is_key_down(int key, BackendFn backend_fn) {
  // Check injector for held keys
  if (input_injector::is_key_down(key))
    return true;

  if (detail::test_mode) {
    // In test mode, also check if there's a queued key press for this key
    if (!detail::key_queue.empty() && !detail::key_queue.front().is_char &&
        detail::key_queue.front().key == key) {
      return true;
    }
    return false;
  }

  return backend_fn(key);
}

template <typename BackendFn>
inline bool is_key_released(int key, BackendFn backend_fn) {
  if (input_injector::consume_release(key))
    return true;
  if (detail::test_mode)
    return false;
  return backend_fn(key);
}

template <typename BackendFn>
inline bool is_gamepad_available(int id, BackendFn backend_fn) {
  if (input_injector::is_gamepad_available(id))
    return true;
  if (detail::test_mode)
    return false;
  return backend_fn(id);
}

template <typename BackendFn>
inline bool is_gamepad_button_pressed(int id, int button,
                                      BackendFn backend_fn) {
  if (input_injector::is_gamepad_available(id))
    return input_injector::consume_gamepad_press(id, button);
  if (detail::test_mode)
    return false;
  return backend_fn(id, button);
}

template <typename BackendFn>
inline bool is_gamepad_button_down(int id, int button, BackendFn backend_fn) {
  if (input_injector::is_gamepad_available(id))
    return input_injector::is_gamepad_button_down(id, button);
  if (detail::test_mode)
    return false;
  return backend_fn(id, button);
}

template <typename BackendFn>
inline float get_gamepad_axis(int id, int axis, BackendFn backend_fn) {
  if (input_injector::is_gamepad_available(id))
    return input_injector::get_gamepad_axis(id, axis);
  if (detail::test_mode)
    return 0.f;
  return backend_fn(id, axis);
}

// Get next character (wraps backend call)
// Note: The queue approach naturally prevents re-reading (chars are popped)
// so we don't use char_consumed flag here - that's for non-queue scenarios
template <typename BackendFn>
inline int get_char_pressed(BackendFn backend_fn) {
  if (detail::test_mode) {
    // Do not discard queued key entries when character polling occurs first.
    // This preserves key events for subsequent is_key_pressed()/is_key_down().
    if (!detail::key_queue.empty() && !detail::key_queue.front().is_char) {
      return 0;
    }
    if (detail::key_queue.empty()) {
      return 0;
    }
    if (detail::key_queue.front().is_char) {
      const int cp = detail::key_queue.front().char_value;
      detail::key_queue.pop();
      return cp;
    }
    return 0;
  }

  return backend_fn();
}

// Test mode: injector FIFO only, never the hardware queue.
template <typename BackendFn> inline int get_key_pressed(BackendFn backend_fn) {
  if (int key = input_injector::pop_key_pressed())
    return key;
  if (detail::test_mode)
    return 0;
  return backend_fn();
}

// Get mouse position (wraps backend call). In test mode the injector
// always answers, active or not: falling through to the OS mouse would
// let a trackpad move move the cursor a script is asserting on.
template <typename Vec2, typename BackendFn>
inline Vec2 get_mouse_position(BackendFn backend_fn) {
  auto &m = input_injector::detail::mouse;
  if (detail::test_mode) {
    return Vec2{m.pos.x, m.pos.y};
  }
  return backend_fn();
}

// Check mouse button pressed (wraps backend call)
template <typename BackendFn>
inline bool is_mouse_button_pressed(int button, BackendFn backend_fn) {
  if (detail::test_mode) {
    // Through the accessor, not the flag: it records that the edge was read,
    // which is what stops it being re-raised on the following frame.
    if (button == 0)
      return input_injector::is_mouse_button_pressed();
    if (button == 1)
      return input_injector::is_mouse_right_button_pressed();
    if (button == 2)
      return input_injector::is_mouse_middle_button_pressed();
    return false;
  }
  return backend_fn(button);
}

// Check mouse button down (wraps backend call)
template <typename BackendFn>
inline bool is_mouse_button_down(int button, BackendFn backend_fn) {
  if (detail::test_mode) {
    if (button == 0)
      return input_injector::is_mouse_button_down();
    if (button == 1)
      return input_injector::is_mouse_right_button_down();
    if (button == 2)
      return input_injector::is_mouse_middle_button_down();
    return false;
  }
  return backend_fn(button);
}

// Check mouse button released (wraps backend call)
template <typename BackendFn>
inline bool is_mouse_button_released(int button, BackendFn backend_fn) {
  if (detail::test_mode) {
    if (button == 0)
      return input_injector::detail::mouse.just_released;
    if (button == 1)
      return input_injector::is_mouse_right_button_released();
    if (button == 2)
      return input_injector::is_mouse_middle_button_released();
    return false;
  }
  return backend_fn(button);
}

template <typename BackendFn>
inline bool is_mouse_button_up(int button, BackendFn backend_fn) {
  if (detail::test_mode)
    return !is_mouse_button_down(button, backend_fn);
  return backend_fn(button);
}

template <typename BackendFn>
inline float get_mouse_wheel_move(BackendFn backend_fn) {
  if (detail::test_mode)
    return input_injector::consume_wheel().y;
  return backend_fn();
}

} // namespace test_input

inline bool is_e2e_running() { return test_input::detail::e2e_running; }
} // namespace testing
} // namespace afterhours
