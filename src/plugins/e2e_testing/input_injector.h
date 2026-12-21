// E2E Testing Framework - Low-level Input Injector
// Synthetic key/mouse state for testing
#pragma once

#include "../key_codes.h"
#include "../../logging.h"
#include "../../pointer_edges.h"
#include "../wheel_delta.h"
#include "concepts.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>
#include <utility>
#include <vector>

// TODO eventually match this exactly 1-1 with UI input system so we can share
// concepts
#include <queue>

namespace afterhours {
namespace testing {
namespace input_injector {

// TODO: support customization
inline constexpr int GAMEPAD_COUNT = 8;
inline constexpr int GAMEPAD_BUTTON_COUNT = 18;
inline constexpr int GAMEPAD_AXIS_COUNT = 6;

namespace detail {
inline std::array<bool, 512> synthetic_keys{};
inline std::array<int, 512> synthetic_press_count{};
// Frames an injected press waits before consume_press reports it. A script
// that presses and asserts in the same step sees nothing -- put a `wait`
// between them.
inline std::array<int, 512> synthetic_press_delay{};
inline std::array<int, 512> synthetic_release_count{};
inline std::array<int, 512> synthetic_release_delay{};
inline std::array<bool, 512> synthetic_press_read{};
inline std::vector<std::string> unread_presses;

inline void note_unread_press(std::string label) {
  unread_presses.push_back(std::move(label));
}

struct MouseState {
  Position pos{}; // Uses Position from concepts.h (satisfies HasPosition)
  Position delta{};
  bool active = false;
  bool left_down = false;     // Matches UI convention
  bool right_down = false;    // Right button (button index 1)
  bool middle_down = false;   // Middle button (button index 2)
  bool just_pressed = false;  // Matches UI convention
  bool just_released = false; // Matches UI convention
  int press_frames = 0;       // Frame counter for multi-frame clicks
  bool auto_release = false;  // When true, release after press_frames expires
  // Set by is_mouse_button_pressed(). The press survives one reset so a reader
  // that runs before the injecting command still sees it; once someone has
  // actually read it that survival is over, or the edge fires twice.
  bool press_read = false;
  // The middle button carries its own edge: is_mouse_button_pressed(2) is a
  // separate question from the left one, and callers bind to it directly.
  bool middle_just_pressed = false;
  bool middle_press_read = false;
  // The right button carries the same pair of edges, plus release edges for
  // both non-left buttons: without them is_mouse_button_pressed(1) could
  // never be true for synthetic input.
  bool right_just_pressed = false;
  bool right_press_read = false;
  bool right_just_released = false;
  bool middle_just_released = false;
};
inline MouseState mouse;

// Synthetic scroll wheel state.
//
// Survives one extra reset, because the reader may run before the command that
// sets it -- HandleScrollInput does exactly that, which is why injected wheel
// events used to do nothing at all. Not drained on read: raylib's
// GetMouseWheelMove() returns the same value for every call within a frame,
// and the injector has to match or it lies about the thing it stands in for.
struct WheelState {
  float x = 0.0f;
  float y = 0.0f;
  WheelDeltaKind kind = WheelDeltaKind::Notched;
};
inline WheelState wheel;
inline bool wheel_fresh = false;
// Same bargain as MouseState::press_read: survive until read, then stop.
inline bool wheel_read = false;

// Trackpad magnification, in NSEvent.magnification units (+0.01 = grow 1%).
//
// Same one-frame survival, but drained on read, because the hardware path
// (gestures::consume_pinch_delta) drains too. Returning it twice made e2e pass
// a wrong implementation and fail a right one.
inline float pinch = 0.0f;
inline bool pinching = false;
inline bool pinch_fresh = false;

struct PendingClick {
  bool pending = false;
  float x = 0, y = 0;
};
inline PendingClick pending_click;

struct KeyHold {
  bool active = false;
  int keycode = 0;
  float remaining = 0.0f;
};
// Drained destructively by pop_key_pressed, like GetKeyPressed.
struct QueuedPress {
  int key = 0;
  int delay = 1;
};
inline std::queue<QueuedPress> key_press_queue{};
inline KeyHold key_hold;

struct GamepadState {
  bool available = false;
  std::array<bool, GAMEPAD_BUTTON_COUNT> down{};
  std::array<uint8_t, GAMEPAD_BUTTON_COUNT> press_count{};
  std::array<int, GAMEPAD_BUTTON_COUNT> press_delay{};
  std::array<int, GAMEPAD_BUTTON_COUNT> release_in{};
  std::array<float, GAMEPAD_AXIS_COUNT> axes{};
};
inline std::array<GamepadState, GAMEPAD_COUNT> gamepads{};

inline void require(bool ok, const char *what) {
  if (ok)
    return;
  log_error("input_injector: {}", what);
  std::abort();
}
} // namespace detail

/// Set a key as synthetically held down.
///
/// Visible to consume_press on the NEXT frame (see synthetic_press_delay).
inline void set_key_down(int key) {
  if (key >= 0 && key < 512) {
    detail::synthetic_keys[key] = true;
    detail::synthetic_press_count[key]++;
    detail::synthetic_press_delay[key] = 1;
    detail::key_press_queue.push({key, 1});
    detail::synthetic_press_read[key] = false;
  }
}

/// Set a key as synthetically held without generating a press event.
/// Use for modifier keys that need to be "down" for chord matching
/// but should NOT appear as "pressed" actions in the InputCollector.
inline void set_key_held(int key) {
  if (key >= 0 && key < 512) {
    detail::synthetic_keys[key] = true;
  }
}

/// Release a synthetically held key
inline void set_key_up(int key) {
  if (key >= 0 && key < 512) {
    if (detail::synthetic_keys[key]) {
      detail::synthetic_release_count[key]++;
      detail::synthetic_release_delay[key] =
          detail::synthetic_press_delay[key] + 1;
    }
    detail::synthetic_keys[key] = false;
  }
}

/// Held state without counting as a read. The layered collector polls levels
/// to know what to suppress, and that shouldn't hide a key no game code saw.
inline bool peek_key_down(int key) {
  return key >= 0 && key < 512 && detail::synthetic_keys[key];
}

/// Check if key is synthetically held
inline bool is_key_down(int key) {
  if (key < 0 || key >= 512 || !detail::synthetic_keys[key])
    return false;
  detail::synthetic_press_read[key] = true;
  return true;
}

/// Check if a synthetic key press is available this frame.
/// The press remains available for the entire frame so that multiple
/// action mappings sharing the same key all see it.  The count is
/// decremented once per frame in reset_frame().
inline bool consume_press(int key) {
  if (key < 0 || key >= 512)
    return false;
  const bool pressed = detail::synthetic_press_count[key] > 0 &&
                       detail::synthetic_press_delay[key] == 0;
  if (pressed)
    detail::synthetic_press_read[key] = true;
  return pressed;
}

/// Pop the next mature injected key press, or 0 when none is ready.
inline int pop_key_pressed() {
  auto &q = detail::key_press_queue;
  if (q.empty() || q.front().delay > 0)
    return 0;
  int key = q.front().key;
  q.pop();
  return key;
}

inline bool consume_release(int key) {
  if (key < 0 || key >= 512)
    return false;
  return detail::synthetic_release_count[key] > 0 &&
         detail::synthetic_release_delay[key] == 0;
}

/// Hold a key for specified duration (seconds)
inline void hold_key_for_duration(int key, float duration) {
  set_key_down(key);
  detail::key_hold = {true, key, duration};
}

/// Update timed key holds (call each frame with delta time)
inline void update_key_hold(float dt) {
  if (detail::key_hold.active) {
    detail::key_hold.remaining -= dt;
    if (detail::key_hold.remaining <= 0) {
      set_key_up(detail::key_hold.keycode);
      detail::key_hold.active = false;
    }
  }
}

inline bool is_valid_gamepad(int id) { return id >= 0 && id < GAMEPAD_COUNT; }
inline bool is_valid_gamepad_button(int button) {
  return button > 0 && button < GAMEPAD_BUTTON_COUNT;
}
inline bool is_valid_gamepad_axis(int axis) {
  return axis >= 0 && axis < GAMEPAD_AXIS_COUNT;
}

inline bool is_gamepad_available(int id) {
  return is_valid_gamepad(id) && detail::gamepads[id].available;
}

inline void set_gamepad_available(int id, bool available) {
  detail::require(is_valid_gamepad(id), "gamepad id out of range");
  detail::gamepads[id] = {};
  detail::gamepads[id].available = available;
}

inline detail::GamepadState &connected_gamepad(int id, int button) {
  detail::require(is_gamepad_available(id), "gamepad is not connected");
  detail::require(is_valid_gamepad_button(button),
                  "gamepad button out of range");
  return detail::gamepads[id];
}

inline void set_gamepad_button_down(int id, int button) {
  auto &pad = connected_gamepad(id, button);
  pad.down[button] = true;
  if (pad.press_count[button] < std::numeric_limits<uint8_t>::max())
    pad.press_count[button]++;
  pad.press_delay[button] = 1;
  pad.release_in[button] = 0;
}

inline void tap_gamepad_button(int id, int button) {
  set_gamepad_button_down(id, button);
  detail::gamepads[id].release_in[button] = 2;
}

inline void set_gamepad_button_up(int id, int button) {
  auto &pad = connected_gamepad(id, button);
  pad.down[button] = false;
  pad.release_in[button] = 0;
}

inline void set_gamepad_axis(int id, int axis, float value) {
  detail::require(is_gamepad_available(id), "gamepad is not connected");
  detail::require(is_valid_gamepad_axis(axis), "gamepad axis out of range");
  detail::gamepads[id].axes[axis] = value;
}

inline bool is_gamepad_button_down(int id, int button) {
  return is_gamepad_available(id) && is_valid_gamepad_button(button) &&
         detail::gamepads[id].down[button];
}

inline bool consume_gamepad_press(int id, int button) {
  if (!is_gamepad_available(id) || !is_valid_gamepad_button(button))
    return false;
  const auto &pad = detail::gamepads[id];
  return pad.press_count[button] > 0 && pad.press_delay[button] == 0;
}

inline float get_gamepad_axis(int id, int axis) {
  if (!is_gamepad_available(id) || !is_valid_gamepad_axis(axis))
    return 0.f;
  return detail::gamepads[id].axes[axis];
}

/// Set mouse position
inline void set_mouse_position(float x, float y) {
  if (detail::mouse.active) {
    detail::mouse.delta.x += x - detail::mouse.pos.x;
    detail::mouse.delta.y += y - detail::mouse.pos.y;
  } else {
    // First synthetic position has no previous point to diff against.
    detail::mouse.delta = {};
  }
  detail::mouse.pos.x = x;
  detail::mouse.pos.y = y;
  detail::mouse.active = true;
}

/// Set mouse position from any HasPosition type
template <HasPosition T> inline void set_mouse_position(const T &pos) {
  set_mouse_position(static_cast<float>(pos.x), static_cast<float>(pos.y));
}

/// Get mouse position
inline void get_mouse_position(float &x, float &y) {
  x = detail::mouse.pos.x;
  y = detail::mouse.pos.y;
}

/// Get mouse position as Position
inline Position get_mouse_position() { return detail::mouse.pos; }

/// Read the synthetic mouse delta. Stable within a frame, like the
/// wheel and like raylib's GetMouseDelta: every reader in the frame sees
/// the same value, and reset_frame() is what clears it. The name is kept
/// for existing callers.
inline Position consume_mouse_delta() { return detail::mouse.delta; }

inline Position get_mouse_delta() { return detail::mouse.delta; }

/// Schedule a click at center of rectangle
inline void schedule_click_at(float x, float y, float w, float h) {
  detail::pending_click = {true, x + w / 2, y + h / 2};
}

/// Execute scheduled click
inline void inject_scheduled_click() {
  if (detail::pending_click.pending) {
    set_mouse_position(detail::pending_click.x, detail::pending_click.y);
    detail::mouse.left_down = true;
    detail::mouse.just_pressed = true;
  }
}

/// Release scheduled click
inline void release_scheduled_click() {
  if (detail::pending_click.pending && detail::mouse.left_down) {
    detail::mouse.left_down = false;
    detail::mouse.just_pressed = false;
    detail::mouse.just_released = true;
    detail::pending_click.pending = false;
  }
}

/// Hold or release the right button across frames. Unlike simulate_right_click
/// this does not auto-release, so scripts can drag with it.
inline void set_right_button_down(bool down) {
  auto &m = detail::mouse;
  if (m.right_down == down)
    return;
  m.active = true;
  m.auto_release = false;
  m.right_down = down;
  if (down) {
    m.right_just_pressed = true;
    m.right_press_read = false;
  } else {
    m.right_just_released = true;
  }
}

/// Check mouse button state
inline bool is_mouse_button_pressed() {
  const bool pressed = detail::mouse.active && detail::mouse.just_pressed;
  detail::mouse.press_read |= pressed;
  return pressed;
}
inline bool is_mouse_button_down() {
  if (detail::mouse.just_pressed)
    detail::mouse.press_read = true;
  return detail::mouse.active && detail::mouse.left_down;
}
inline bool is_mouse_right_button_down() {
  if (detail::mouse.right_just_pressed)
    detail::mouse.right_press_read = true;
  return detail::mouse.active && detail::mouse.right_down;
}
inline bool is_mouse_middle_button_down() {
  if (detail::mouse.middle_just_pressed)
    detail::mouse.middle_press_read = true;
  return detail::mouse.active && detail::mouse.middle_down;
}
inline bool is_mouse_middle_button_pressed() {
  const bool pressed = detail::mouse.active && detail::mouse.middle_just_pressed;
  detail::mouse.middle_press_read |= pressed;
  return pressed;
}
inline bool is_mouse_right_button_pressed() {
  const bool pressed = detail::mouse.active && detail::mouse.right_just_pressed;
  detail::mouse.right_press_read |= pressed;
  return pressed;
}
inline bool is_mouse_button_released() {
  return detail::mouse.active && detail::mouse.just_released;
}
inline bool is_mouse_right_button_released() {
  return detail::mouse.active && detail::mouse.right_just_released;
}
inline bool is_mouse_middle_button_released() {
  return detail::mouse.active && detail::mouse.middle_just_released;
}

/// Queue one real transition at its own point, as a backend event does.
///
/// The levels beside this cannot state a tap that began and ended between
/// frames, or a press whose hand has since dragged elsewhere, which is why
/// scripted input could never show either bug: an injected click holds the
/// button across frames on purpose. Points are content space, like every
/// other injected position. The levels are moved too, so a reader asking
/// where the hand is now gets the end of the gesture and not its start.
inline void queue_pointer_edge(int button, bool down, float x, float y,
                               std::uint8_t modifiers = 0) {
  auto &m = detail::mouse;
  m.active = true;
  m.pos.x = x;
  m.pos.y = y;
  if (button == 0)
    m.left_down = down;
  else if (button == 1)
    m.right_down = down;
  else if (button == 2)
    m.middle_down = down;
  pointer::push_edge({.button = button,
                      .down = down,
                      .x = x,
                      .y = y,
                      .modifiers = modifiers,
                      .content_space = true});
}

/// A whole tap between frames, optionally ending somewhere else.
inline void queue_pointer_tap(int button, float x, float y, float up_x,
                              float up_y, std::uint8_t modifiers = 0) {
  queue_pointer_edge(button, true, x, y, modifiers);
  queue_pointer_edge(button, false, up_x, up_y, modifiers);
}
inline void queue_pointer_tap(int button, float x, float y,
                              std::uint8_t modifiers = 0) {
  queue_pointer_tap(button, x, y, x, y, modifiers);
}

/// Set scroll wheel delta for the current frame
inline void set_mouse_wheel(float dx, float dy,
                            WheelDeltaKind kind = WheelDeltaKind::Notched) {
  detail::wheel.x = dx;
  detail::wheel.y = dy;
  detail::wheel.kind = kind;
  detail::wheel_fresh = true;
  detail::wheel_read = false;
  // Wheel injection should be observable even if no prior mouse move occurred.
  detail::mouse.active = true;
  // And as an event at the point it was injected over, so a script can
  // state a wheel that started over one pane and then move the pointer.
  pointer::push_scroll({.dx = dx,
                        .dy = dy,
                        .x = detail::mouse.pos.x,
                        .y = detail::mouse.pos.y,
                        .precise = kind == WheelDeltaKind::Precise,
                        .content_space = true});
}

/// Read the synthetic wheel delta. Stable within a frame, like raylib's, so
/// every reader in a frame sees it -- but the frame it is read is its last.
inline WheelDeltaKind consume_wheel_kind() {
  if (detail::wheel.x != 0.f || detail::wheel.y != 0.f)
    detail::wheel_read = true;
  return detail::wheel.kind;
}

inline Position consume_wheel() {
  if (detail::wheel.x != 0.f || detail::wheel.y != 0.f)
    detail::wheel_read = true;
  return Position{detail::wheel.x, detail::wheel.y};
}

/// Set the pinch magnification delta for the current frame.
inline void set_pinch(float delta) {
  detail::pinch = delta;
  detail::pinching = delta != 0.f;
  detail::pinch_fresh = true;
}

/// Read the synthetic pinch delta, then zero it. Delivered exactly once,
/// whenever the consumer runs, matching the hardware accessor.
inline float consume_pinch() {
  const float v = detail::pinch;
  detail::pinch = 0.f;
  return v;
}
inline bool is_pinching() { return detail::pinching; }

/// Reset per-frame state (call at start of frame)
inline void reset_frame() {
  detail::mouse.just_pressed = false;
  detail::mouse.just_released = false;
  detail::mouse.middle_just_pressed = false;
  detail::mouse.right_just_pressed = false;
  detail::mouse.right_just_released = false;
  detail::mouse.middle_just_released = false;
  detail::mouse.delta = {};
  if (detail::wheel_read) {
    // Somebody consumed it this frame. Delivering it again next frame is how
    // one injected notch used to apply twice.
    detail::wheel = {};
    detail::wheel_fresh = false;
    detail::wheel_read = false;
    pointer::clear_scrolls();
  } else if (detail::wheel_fresh) {
    detail::wheel_fresh = false; // survive this reset, clear on the next
  } else {
    detail::wheel = {};
    pointer::clear_scrolls();
  }
  if (detail::pinch_fresh) {
    detail::pinch_fresh = false; // survive this reset, clear on the next
  } else {
    detail::pinch = 0.0f;
    detail::pinching = false;
  }
  // Tick key press delays and consume presses from the previous frame.
  // Delays are decremented here so that all callers within a single
  // frame see the same delay value.  Counts are decremented here so
  // that a press is available for the entire frame it fires on.
  for (int i = 0; i < 512; i++) {
    if (detail::synthetic_press_delay[i] > 0) {
      detail::synthetic_press_delay[i]--;
    } else if (detail::synthetic_press_count[i] > 0) {
      if (--detail::synthetic_press_count[i] == 0 &&
          !detail::synthetic_press_read[i])
        detail::note_unread_press("key '" + key_to_name(i) + "'");
    }
    if (detail::synthetic_release_delay[i] > 0) {
      detail::synthetic_release_delay[i]--;
    } else if (detail::synthetic_release_count[i] > 0) {
      detail::synthetic_release_count[i]--;
    }
  }
  for (auto &pad : detail::gamepads) {
    for (int b = 0; b < GAMEPAD_BUTTON_COUNT; b++) {
      if (pad.press_delay[b] > 0) {
        pad.press_delay[b]--;
      } else if (pad.press_count[b] > 0) {
        pad.press_count[b]--;
      }
      if (pad.release_in[b] > 0 && --pad.release_in[b] == 0)
        pad.down[b] = false;
    }
  }
  std::queue<detail::QueuedPress> matured;
  while (!detail::key_press_queue.empty()) {
    detail::QueuedPress p = detail::key_press_queue.front();
    detail::key_press_queue.pop();
    if (p.delay > 0)
      p.delay--;
    matured.push(p);
  }
  detail::key_press_queue = std::move(matured);
}

inline std::vector<std::string> take_unread_presses() {
  std::vector<std::string> out = std::move(detail::unread_presses);
  detail::unread_presses.clear();
  return out;
}

/// Clear all synthetic input state
inline void reset_all() {
  detail::synthetic_keys.fill(false);
  detail::synthetic_press_count.fill(0);
  detail::synthetic_press_delay.fill(0);
  detail::synthetic_release_count.fill(0);
  detail::synthetic_release_delay.fill(0);
  std::queue<detail::QueuedPress>().swap(detail::key_press_queue);
  detail::synthetic_press_read.fill(false);
  detail::unread_presses.clear();
  detail::mouse = {};
  detail::pending_click = {};
  detail::key_hold = {};
  detail::gamepads = {};
  detail::wheel = {};
  detail::wheel_fresh = false;
  detail::wheel_read = false;
  detail::pinch = 0.0f;
  detail::pinching = false;
  detail::pinch_fresh = false;
  pointer::clear_all();
}

} // namespace input_injector

// Shared state for shift_tab command (needs to be accessible from both
// ui_commands.h and command_handlers.h)
namespace shift_tab_detail {
inline int release_countdown = 0;
inline void reset() { release_countdown = 0; }
} // namespace shift_tab_detail

} // namespace testing
} // namespace afterhours
