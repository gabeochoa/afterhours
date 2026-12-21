// Synthetic input: the always-compiled injector below the e2e harness.
//
// Hanabi #172. A soak driver in the binary a person runs could not drive a
// wheel, a key or a click at all: every input reader consulted the injector
// only under AFTER_HOURS_ENABLE_E2E_TESTING, so the choice was measuring a
// different build or mutating scroll state by hand and skipping the input
// handlers the bug report named. The state, the frame queue and the reader
// wrappers therefore live here, below e2e; the scripting, assertions and
// command runner stay behind the e2e macro.
//
// THE SHIPPING BOUNDARY, stated plainly because this code is in a shipping
// binary now:
//
//   - Default off, and nothing in this header ever arms it. It reads no
//     environment variable, argument, file, socket or IPC message, and it
//     registers no command. The only way in is a direct in-process C++ call
//     to arm() from code the app already runs with its own privileges, so
//     this header creates no new external surface and arm() is not an
//     authorization check. An app that exposes arm() to a remote or
//     scriptable command has built that surface itself and owes its own
//     policy for it.
//   - While disarmed, post() refuses every event and the readers in
//     input_system.h / graphics.h answer from hardware alone (one bool
//     check). disarm() drops all pending and held synthetic state, so a
//     soak cannot leave a button stuck for the person who takes over.
//   - While armed, synthetic input is the ONLY input: real mouse, keys,
//     wheel, text, pinch and gamepads are suppressed rather than merged.
//     That is the e2e harness's long-standing test-mode bargain, it keeps a
//     soak deterministic on a machine somebody is touching, and it means
//     an app must disarm() before handing the window back.
//   - The one compile-time exception is a build that defines
//     AFTER_HOURS_ENABLE_E2E_TESTING, where injected keys and gamepads were
//     always visible additively even outside test mode (graphics key tests
//     push a key and never set it). That macro is the app opting into the
//     test harness, CLI runner included; it is not a route this header opens
//     in an ordinary build.
//
// Frame contract, the same one the e2e runner has always used:
//
//   synthetic_input::arm();
//   each frame:  synthetic_input::begin_frame();
//                synthetic_input::post(synthetic_input::MouseWheel{0, -1});
//                systems.run(dt);
//   synthetic_input::disarm();
//
// begin_frame() is what ages edges: a wheel read this frame is spent, an
// unread wheel or press survives one reset for readers that run before the
// driver (hanabi #407), and a key press posted this frame is visible on the
// next. Call it once per frame, before posting, on the input thread; none
// of this state is thread-safe, exactly like the backend input it replaces.
// Window resize and other OS window events are not input and are not here:
// an app already owns graphics::set_window_size and friends.
#pragma once

#include "../logging.h"
#include "key_codes.h"
#include "wheel_delta.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <queue>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace afterhours {
namespace synthetic_input {

/// Any type with x and y coordinate members.
template <typename T>
concept HasPosition = requires(T t) {
  { t.x } -> std::convertible_to<float>;
  { t.y } -> std::convertible_to<float>;
};

/// Simple position, so this header owes no backend a vector type.
struct Position {
  float x = 0;
  float y = 0;

  Position() = default;
  Position(float x_, float y_) : x(x_), y(y_) {}

  template <HasPosition T>
  Position(const T &other)
      : x(static_cast<float>(other.x)), y(static_cast<float>(other.y)) {}
};

static_assert(HasPosition<Position>, "Position must satisfy HasPosition");

namespace detail {
inline bool armed_state = false;

// Injected keys/gamepads may be consulted at all. Armed, or a build that
// compiled the e2e harness in and kept its old additive spelling (see the
// boundary note at the top). Mouse, wheel and text were never additive:
// they are armed-only in every build.
inline bool injected_keys_visible() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
  return true;
#else
  return armed_state;
#endif
}
} // namespace detail

/// Whether synthetic input currently owns the readers.
[[nodiscard]] inline bool armed() { return detail::armed_state; }

// Low-level synthetic state. Shared with the e2e harness, which reaches it
// as testing::input_injector; app code should post() events below instead
// of writing this by hand, because post() is what refuses while disarmed
// and validates what it is given.
namespace injector {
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
  } else if (detail::wheel_fresh) {
    detail::wheel_fresh = false; // survive this reset, clear on the next
  } else {
    detail::wheel = {};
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
}

} // namespace injector

// The frame queue (text, click auto-release, read-survival) and the reader
// wrappers input_system.h and graphics.h call. The e2e harness reaches it
// as testing::test_input.
namespace queued {
struct KeyPress {
  int key = 0;
  bool is_char = false;
  int char_value = 0;
};

namespace detail {
inline bool e2e_running = false;
inline std::queue<KeyPress> key_queue;
// The e2e spelling of synthetic_input::detail::armed_state. One flag,
// not two that can disagree: existing code assigning test_mode
// directly keeps working, and arm()/disarm() are the shipping
// spellings that also clear stale state on the transition.
inline bool &test_mode = synthetic_input::detail::armed_state;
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
  injector::set_key_down(key);
  injector::set_key_up(key);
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
  injector::set_mouse_position(x, y);
}

// Set mouse position from any HasPosition type
template <HasPosition T> inline void set_mouse_position(const T &pos) {
  set_mouse_position(static_cast<float>(pos.x), static_cast<float>(pos.y));
}

// Simulate mouse press (auto-releases after press_frames expires)
inline void simulate_mouse_press() {
  auto &m = injector::detail::mouse;
  m.left_down = true;
  m.just_pressed = true;
  m.press_read = false;
  m.press_frames = 1;
  m.auto_release = true;
  m.active = true;
}

// Simulate mouse release
inline void simulate_mouse_release() {
  auto &m = injector::detail::mouse;
  m.left_down = false;
  m.just_released = true;
  m.press_frames = 0;
  m.auto_release = false;
  m.active = true;
}

// Click at position (press + release on next frame)
inline void simulate_click(float x, float y) {
  set_mouse_position(x, y);
  simulate_mouse_press();
}

// Secondary click. Held for one frame then released by reset_frame, same as
// the left button, so the UI sees a clean down-then-up transition.
inline void simulate_right_click(float x, float y) {
  set_mouse_position(x, y);
  auto &m = injector::detail::mouse;
  m.active = true;
  m.right_down = true;
  m.right_just_pressed = true;
  m.right_press_read = false;
  m.press_frames = 1;
  m.auto_release = true;
}

inline void set_right_button_down(bool down) {
  injector::set_right_button_down(down);
}

inline void simulate_right_press(float x, float y) {
  set_mouse_position(x, y);
  auto &m = injector::detail::mouse;
  m.right_down = true;
  m.right_just_pressed = true;
  m.right_press_read = false;
  m.press_frames = 1;
  m.auto_release = false;
  m.active = true;
}

inline void simulate_right_release() {
  auto &m = injector::detail::mouse;
  m.right_down = false;
  m.right_just_released = true;
  m.press_frames = 0;
  m.auto_release = false;
  m.active = true;
}

// Middle click. Same one-frame hold and auto-release as the other two.
inline void simulate_middle_click(float x, float y) {
  set_mouse_position(x, y);
  auto &m = injector::detail::mouse;
  m.active = true;
  m.middle_down = true;
  m.middle_just_pressed = true;
  m.middle_press_read = false;
  m.press_frames = 1;
  m.auto_release = true;
}

// Reset per-frame state
inline void reset_frame() {
  detail::key_consumed = false;
  detail::char_consumed = false;

  // Save press_frames before injector reset clears flags
  auto &m = injector::detail::mouse;
  int pf = m.press_frames;
  const bool press_seen = m.press_read;
  const bool middle_press_seen = m.middle_press_read;
  const bool right_press_seen = m.right_press_read;
  if (m.just_pressed && !press_seen && !(pf > 0 && m.left_down))
    injector::detail::note_unread_press("left mouse button");
  if (m.right_just_pressed && !right_press_seen && !(pf > 0 && m.right_down))
    injector::detail::note_unread_press("right mouse button");
  if (m.middle_just_pressed && !middle_press_seen &&
      !(pf > 0 && m.middle_down))
    injector::detail::note_unread_press("middle mouse button");
  m.press_read = false;
  m.middle_press_read = false;
  m.right_press_read = false;

  // Clears just_pressed/just_released unconditionally
  injector::reset_frame();

  // Restore just_pressed if we still have press frames remaining
  // (simulate_mouse_press sets press_frames=1, so just_pressed survives
  // one reset_frame call after the injection frame)
  // Either button holds the press open. Gating this on left_down alone left a
  // right-click held down forever -- press_frames never decremented and
  // right_down never cleared -- so every later script in the run saw a stuck
  // secondary button.
  const bool any_down = m.left_down || m.right_down || m.middle_down;
  if (pf > 0 && any_down) {
    m.press_frames = pf - 1;
    // Only re-raise the edge if nothing read it on the frame just ended. The
    // window exists for readers that run before the injecting command; holding
    // it open past an actual read made one `click` fire a cycling handler
    // twice, and the button stays down either way.
    m.just_pressed |= m.left_down && !press_seen;
    m.middle_just_pressed |= m.middle_down && !middle_press_seen;
    m.right_just_pressed |= m.right_down && !right_press_seen;
  } else if (m.auto_release && any_down) {
    // Auto-release: simulate_click/simulate_mouse_press set auto_release
    // and press_frames=1. Once press_frames expires, release the button
    // so subsequent clicks see a clean down-transition and produce
    // just_pressed=true in the UI system.
    // just_released is the LEFT button's flag; setting it for a right-only
    // press would fake a left click that never happened. Each button gets
    // its own release edge instead.
    m.just_released |= m.left_down;
    m.right_just_released |= m.right_down;
    m.middle_just_released |= m.middle_down;
    m.left_down = false;
    m.right_down = false;
    m.middle_down = false;
    m.auto_release = false;
    m.press_frames = 0;
  }
}

// Clear all test input state
inline void reset_all() {
  clear_queue();
  injector::reset_all();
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
  if (synthetic_input::detail::injected_keys_visible() &&
      injector::consume_press(key))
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
  if (synthetic_input::detail::injected_keys_visible() &&
      injector::peek_key_down(key))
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
  if (synthetic_input::detail::injected_keys_visible() &&
      injector::is_key_down(key))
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
  if (synthetic_input::detail::injected_keys_visible() &&
      injector::consume_release(key))
    return true;
  if (detail::test_mode)
    return false;
  return backend_fn(key);
}

template <typename BackendFn>
inline bool is_gamepad_available(int id, BackendFn backend_fn) {
  if (synthetic_input::detail::injected_keys_visible() &&
      injector::is_gamepad_available(id))
    return true;
  if (detail::test_mode)
    return false;
  return backend_fn(id);
}

template <typename BackendFn>
inline bool is_gamepad_button_pressed(int id, int button,
                                      BackendFn backend_fn) {
  if (synthetic_input::detail::injected_keys_visible() &&
      injector::is_gamepad_available(id))
    return injector::consume_gamepad_press(id, button);
  if (detail::test_mode)
    return false;
  return backend_fn(id, button);
}

template <typename BackendFn>
inline bool is_gamepad_button_down(int id, int button, BackendFn backend_fn) {
  if (synthetic_input::detail::injected_keys_visible() &&
      injector::is_gamepad_available(id))
    return injector::is_gamepad_button_down(id, button);
  if (detail::test_mode)
    return false;
  return backend_fn(id, button);
}

template <typename BackendFn>
inline float get_gamepad_axis(int id, int axis, BackendFn backend_fn) {
  if (synthetic_input::detail::injected_keys_visible() &&
      injector::is_gamepad_available(id))
    return injector::get_gamepad_axis(id, axis);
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
  if (synthetic_input::detail::injected_keys_visible()) {
    if (int key = injector::pop_key_pressed())
      return key;
  }
  if (detail::test_mode)
    return 0;
  return backend_fn();
}

// Get mouse position (wraps backend call). In test mode the injector
// always answers, active or not: falling through to the OS mouse would
// let a trackpad move move the cursor a script is asserting on.
template <typename Vec2, typename BackendFn>
inline Vec2 get_mouse_position(BackendFn backend_fn) {
  auto &m = injector::detail::mouse;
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
      return injector::is_mouse_button_pressed();
    if (button == 1)
      return injector::is_mouse_right_button_pressed();
    if (button == 2)
      return injector::is_mouse_middle_button_pressed();
    return false;
  }
  return backend_fn(button);
}

// Check mouse button down (wraps backend call)
template <typename BackendFn>
inline bool is_mouse_button_down(int button, BackendFn backend_fn) {
  if (detail::test_mode) {
    if (button == 0)
      return injector::is_mouse_button_down();
    if (button == 1)
      return injector::is_mouse_right_button_down();
    if (button == 2)
      return injector::is_mouse_middle_button_down();
    return false;
  }
  return backend_fn(button);
}

// Check mouse button released (wraps backend call)
template <typename BackendFn>
inline bool is_mouse_button_released(int button, BackendFn backend_fn) {
  if (detail::test_mode) {
    if (button == 0)
      return injector::detail::mouse.just_released;
    if (button == 1)
      return injector::is_mouse_right_button_released();
    if (button == 2)
      return injector::is_mouse_middle_button_released();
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
    return injector::consume_wheel().y;
  return backend_fn();
}
} // namespace queued

/// Take the input readers over, clearing anything stale first. A no-op when
/// already armed, so a driver may say it every frame. See the boundary note
/// at the top: direct in-process call only, real input suppressed until
/// disarm().
inline void arm() {
  if (detail::armed_state)
    return;
  queued::reset_all();
  detail::armed_state = true;
}

/// Hand the readers back to hardware and drop every pending or held
/// synthetic event with it.
inline void disarm() {
  queued::reset_all();
  detail::armed_state = false;
}

/// Arms on construction and disarms on destruction, but only when this
/// object is the one that armed: a nested soak must not hand the window
/// back in the middle of the outer one.
struct ScopedArm {
  ScopedArm() : owns_(!armed()) { arm(); }
  ~ScopedArm() {
    if (owns_)
      disarm();
  }
  ScopedArm(const ScopedArm &) = delete;
  ScopedArm &operator=(const ScopedArm &) = delete;

private:
  bool owns_;
};

/// Age one frame of synthetic state. Once per frame, before posting that
/// frame's events; false (and nothing aged) while disarmed, so a loop that
/// calls it unconditionally costs one branch in a shipping binary.
inline bool begin_frame() {
  if (!detail::armed_state)
    return false;
  queued::reset_frame();
  return true;
}

// One event, in the units the readers already speak: mouse position in the
// same content space as input::get_mouse_position(), wheel in backend
// notches or precise deltas by kind, keys as afterhours::keys codes, pinch
// in NSEvent.magnification units, gamepad axes in [-1, 1].
struct MouseMove {
  float x = 0.f;
  float y = 0.f;
};
/// A held button transition (0 left, 1 right, 2 middle). Repeating the
/// state a button is already in is not an edge.
struct MouseButton {
  int button = 0;
  bool down = true;
};
/// Press at a position and release on the following frame, the e2e click.
struct MouseClick {
  float x = 0.f;
  float y = 0.f;
  int button = 0;
};
struct MouseWheel {
  float x = 0.f;
  float y = 0.f;
  WheelDeltaKind kind = WheelDeltaKind::Notched;
};
/// A key transition. held_only holds the key without a press edge, which is
/// what a modifier in a chord wants. A press is visible on the next frame,
/// as it is in the e2e queue.
struct Key {
  int key = 0;
  bool down = true;
  bool held_only = false;
};
/// Press and release: the press lands next frame, the release the one after.
struct KeyTap {
  int key = 0;
};
/// One Unicode scalar for get_char_pressed(), in posting order.
struct TextCodepoint {
  int codepoint = 0;
};
struct Pinch {
  float delta = 0.f;
};
struct GamepadConnection {
  int id = 0;
  bool connected = true;
};
struct GamepadButton {
  int id = 0;
  int button = 0;
  bool down = true;
};
struct GamepadAxis {
  int id = 0;
  int axis = 0;
  float value = 0.f;
};

using Event = std::variant<MouseMove, MouseButton, MouseClick, MouseWheel, Key,
                           KeyTap, TextCodepoint, Pinch, GamepadConnection,
                           GamepadButton, GamepadAxis>;

namespace detail {
inline bool finite(float a, float b) {
  return std::isfinite(a) && std::isfinite(b);
}
inline bool valid_key(int key) { return key > 0 && key < 512; }

// Held transitions for the three buttons, with the press window the e2e
// mouse_down command sets: press_frames = 1 lets an unread edge survive
// one begin_frame() for a reader that runs before the driver, and
// auto_release off because held means held until the matching up.
inline bool mouse_button(int button, bool down) {
  auto &m = injector::detail::mouse;
  bool *is_down = button == 0   ? &m.left_down
                  : button == 1 ? &m.right_down
                  : button == 2 ? &m.middle_down
                                : nullptr;
  if (!is_down)
    return false;
  if (*is_down == down)
    return true; // already there: no new edge to invent
  m.active = true;
  m.auto_release = false;
  *is_down = down;
  if (down) {
    m.press_frames = 1;
    if (button == 0) {
      m.just_pressed = true;
      m.press_read = false;
    } else if (button == 1) {
      m.right_just_pressed = true;
      m.right_press_read = false;
    } else {
      m.middle_just_pressed = true;
      m.middle_press_read = false;
    }
  } else {
    m.press_frames = 0;
    if (button == 0)
      m.just_released = true;
    else if (button == 1)
      m.right_just_released = true;
    else
      m.middle_just_released = true;
  }
  return true;
}
} // namespace detail

/// Post one synthetic event. False while disarmed, and false for an event
/// no backend could have produced (a non-finite position, button 7, a
/// surrogate codepoint, a gamepad that is not connected) -- refused rather
/// than clamped into a gesture the driver did not ask for. The one clamp is
/// a gamepad axis, where hardware saturates too.
inline bool post(const Event &event) {
  if (!detail::armed_state)
    return false;
  return std::visit(
      [](const auto &e) -> bool {
        using T = std::decay_t<decltype(e)>;
        if constexpr (std::is_same_v<T, MouseMove>) {
          if (!detail::finite(e.x, e.y))
            return false;
          injector::set_mouse_position(e.x, e.y);
        } else if constexpr (std::is_same_v<T, MouseButton>) {
          return detail::mouse_button(e.button, e.down);
        } else if constexpr (std::is_same_v<T, MouseClick>) {
          if (!detail::finite(e.x, e.y) || e.button < 0 || e.button > 2)
            return false;
          if (e.button == 0)
            queued::simulate_click(e.x, e.y);
          else if (e.button == 1)
            queued::simulate_right_click(e.x, e.y);
          else
            queued::simulate_middle_click(e.x, e.y);
        } else if constexpr (std::is_same_v<T, MouseWheel>) {
          if (!detail::finite(e.x, e.y))
            return false;
          injector::set_mouse_wheel(e.x, e.y, e.kind);
        } else if constexpr (std::is_same_v<T, Key>) {
          if (!detail::valid_key(e.key))
            return false;
          if (!e.down)
            injector::set_key_up(e.key);
          else if (e.held_only)
            injector::set_key_held(e.key);
          else
            injector::set_key_down(e.key);
        } else if constexpr (std::is_same_v<T, KeyTap>) {
          if (!detail::valid_key(e.key))
            return false;
          queued::push_key(e.key);
        } else if constexpr (std::is_same_v<T, TextCodepoint>) {
          if (e.codepoint <= 0 || e.codepoint > 0x10FFFF ||
              (e.codepoint >= 0xD800 && e.codepoint <= 0xDFFF))
            return false;
          queued::push_char(e.codepoint);
        } else if constexpr (std::is_same_v<T, Pinch>) {
          if (!std::isfinite(e.delta))
            return false;
          injector::set_pinch(e.delta);
        } else if constexpr (std::is_same_v<T, GamepadConnection>) {
          if (!injector::is_valid_gamepad(e.id))
            return false;
          injector::set_gamepad_available(e.id, e.connected);
        } else if constexpr (std::is_same_v<T, GamepadButton>) {
          // The injector aborts on a disconnected pad, which is right for
          // a script and wrong for a soak in a shipping binary.
          if (!injector::is_gamepad_available(e.id) ||
              !injector::is_valid_gamepad_button(e.button))
            return false;
          if (e.down)
            injector::set_gamepad_button_down(e.id, e.button);
          else
            injector::set_gamepad_button_up(e.id, e.button);
        } else if constexpr (std::is_same_v<T, GamepadAxis>) {
          if (!injector::is_gamepad_available(e.id) ||
              !injector::is_valid_gamepad_axis(e.axis) ||
              !std::isfinite(e.value))
            return false;
          injector::set_gamepad_axis(e.id, e.axis,
                                     std::clamp(e.value, -1.f, 1.f));
        }
        return true;
      },
      event);
}

/// Queue a UTF-8 string as text codepoints. False while disarmed or when
/// the bytes are not valid UTF-8, with nothing queued either way.
inline bool post_text(std::string_view text) {
  return detail::armed_state && queued::push_text(text);
}

} // namespace synthetic_input
} // namespace afterhours
