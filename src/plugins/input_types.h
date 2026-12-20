#pragma once

// What input is, without asking a backend for it.
//
// input_system.h implements one static API three times, for raylib, sokol,
// and no backend. Naming a mouse position, a chord, or a binding used to
// parse the arm that was selected plus the window manager behind it, which
// is how UI context paid for three backends to hold a vec2. The values live
// here, input keeps every old spelling as an alias, and the only backend
// name below is the declaration of the pointer sample input_system.h
// defines.

#include <cstdint>
#include <variant>
#include <vector>

#include "../host_types.h"
#include "key_codes.h"
#include "wheel_delta.h"

namespace afterhours::input_types {

inline constexpr int MAX_GAMEPAD_ID = 8;
inline constexpr int MAX_MOUSE_BUTTONS = 8;

using MouseButton = int;
using KeyCode = int;
using GamepadID = int;

#ifdef AFTER_HOURS_USE_RAYLIB
using MousePosition = raylib::Vector2;
using GamepadAxis = raylib::GamepadAxis;
using GamepadButton = raylib::GamepadButton;
#else
// Vector2Type, not MyVec2: a host that replaced the vector replaced this
// too, where the old spelling simply did not compile.
using MousePosition = Vector2Type;
using GamepadAxis = int;

// GamepadButton must be a distinct type (not int) so that
// AnyInput = variant<KeyChord, GamepadAxisWithDir, GamepadButton, ...>
// does not have duplicate int alternatives.
struct GamepadButton {
  int value = 0;
  GamepadButton() = default;
  explicit GamepadButton(int v) : value(v) {}
  bool operator==(const GamepadButton &) const = default;
};
#endif

// One frame of pointer, as the backend saw it. UI state can be handed a
// sample, by a test or a replay, without a backend in the TU at all.
struct PointerSample {
  MousePosition pos{-1.f, -1.f};
  bool left_down = false;
  bool right_down = false;
  bool middle_down = false;
};

// Defined in input_system.h, where the backends are. A TU that samples
// the real pointer includes that header, the same bargain
// texture_manager.h makes for draw_texture_pro.
PointerSample sample_pointer();

enum struct DeviceMedium {
  None,
  Keyboard,
  GamepadButton,
  GamepadAxis,
  MouseAxis,
};

struct ActionDone {
  DeviceMedium medium;
  GamepadID id;
  int action;
  float amount_pressed;
  float length_pressed;
  KeyCode matched_key = 0;
  uint8_t required_modifiers = 0;
  bool has_explicit_modifiers = false;

  ActionDone() = default;
  ActionDone(const ActionDone &) = default;
  ActionDone(ActionDone &&) = default;
  ActionDone &operator=(const ActionDone &) = default;
  ActionDone &operator=(ActionDone &&) = default;

  ActionDone(DeviceMedium m, GamepadID i, int a, float amount, float length,
             KeyCode key = 0, uint8_t mods = 0, bool explicit_mods = false)
      : medium(m), id(i), action(a), amount_pressed(amount),
        length_pressed(length), matched_key(key), required_modifiers(mods),
        has_explicit_modifiers(explicit_mods) {}
};

using ActionDoneInputAction = ActionDone;

struct KeyChord {
  KeyCode key = 0;
  uint8_t required_modifiers = 0;
  bool has_explicit_modifiers = false;

  static constexpr uint8_t MOD_SHIFT = 1;
  static constexpr uint8_t MOD_CTRL = 2;
  static constexpr uint8_t MOD_ALT = 4;
  static constexpr uint8_t MOD_SUPER = 8;

  KeyChord() = default;
  // NOLINTNEXTLINE(google-explicit-constructor)
  KeyChord(KeyCode k)
      : key(k), required_modifiers(0), has_explicit_modifiers(false) {}
  KeyChord(KeyCode k, uint8_t mods)
      : key(k), required_modifiers(mods), has_explicit_modifiers(true) {}
  bool operator==(const KeyChord &) const = default;
};

template <typename KeyCheckFn> uint8_t modifiers_from(KeyCheckFn key_check) {
  uint8_t mods = 0;
  if (key_check(keys::LEFT_SHIFT) || key_check(keys::RIGHT_SHIFT))
    mods |= KeyChord::MOD_SHIFT;
  if (key_check(keys::LEFT_CONTROL) || key_check(keys::RIGHT_CONTROL))
    mods |= KeyChord::MOD_CTRL;
  if (key_check(keys::LEFT_ALT) || key_check(keys::RIGHT_ALT))
    mods |= KeyChord::MOD_ALT;
  if (key_check(keys::LEFT_SUPER) || key_check(keys::RIGHT_SUPER))
    mods |= KeyChord::MOD_SUPER;
  return mods;
}

struct GamepadAxisWithDir {
  GamepadAxis axis;
  int dir = -1;
  bool operator==(const GamepadAxisWithDir &) const = default;
};

enum struct MouseAxis { X, Y };

struct MouseAxisWithDir {
  MouseAxis axis;
  int dir = -1;
  bool operator==(const MouseAxisWithDir &) const = default;
};

using AnyInput =
    std::variant<KeyChord, GamepadAxisWithDir, GamepadButton, MouseAxisWithDir>;
using ValidInputs = std::vector<AnyInput>;

} // namespace afterhours::input_types
