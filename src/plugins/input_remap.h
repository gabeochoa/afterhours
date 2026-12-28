#pragma once

// Press-any-key remapping, without the widget.
//
// The pieces existed -- actions_using for conflicts, input_prompts for
// labels, input_binding_codec for persistence -- but nothing joined them
// into "click Remap, press a key, see the conflict", so pharmasea's remap
// popup stayed commented out. This is the state machine; ui/remap_field.h
// is one button over it, and a game with its own UI can drive this directly.
//
//   key_remap::Capture capture;
//   capture.begin(Action::Jump);
//   // per frame, while capture.listening():
//   capture.poll(mapping);            // keys, pad buttons, sticks
//   if (capture.state() == key_remap::State::Conflict) show_who_owns_it();
//   capture.confirm_steal(mapping);   // or keep_listening() / cancel()
//
// Escape cancels. A keyboard capture replaces the action's keyboard
// bindings and leaves its gamepad ones alone, and the reverse: remapping
// Jump on a pad must not delete Space.

#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <vector>

#include "input_prompts.h"

namespace afterhours::key_remap {

using Mapping = std::map<int, input::ValidInputs>;

enum class State { Idle, Listening, Conflict, Accepted, Cancelled };
// What a binding another action already owns does. Refuse is the default
// because stealing silently is how a player loses Pause.
enum class Policy { Refuse, Steal, Share };

inline bool is_modifier(int key) {
  return key >= keys::LEFT_SHIFT && key <= keys::RIGHT_SUPER;
}

// Replace one device's bindings for an action, keep the other device's.
inline void apply_binding(Mapping &mapping, int action,
                          const input::AnyInput &binding) {
  const auto device = input_prompts::device_for(binding);
  auto &bindings = mapping[action];
  std::erase_if(bindings, [&](const input::AnyInput &b) {
    return input_prompts::device_for(b) == device;
  });
  bindings.push_back(binding);
}

inline std::vector<int> conflicts_for(const Mapping &mapping, int action,
                                      const input::AnyInput &binding) {
  std::vector<int> out = input::actions_using(mapping, binding);
  std::erase(out, action);
  return out;
}

struct Capture {
  void begin(int action) {
    target_action = action;
    capture_state = State::Listening;
    pending_binding.reset();
    conflicting_actions.clear();
    axes_primed = false;
  }
  void cancel() { capture_state = State::Cancelled; }
  void reset() { capture_state = State::Idle; }
  void keep_listening() {
    pending_binding.reset();
    conflicting_actions.clear();
    capture_state = State::Listening;
    axes_primed = false;
  }

  [[nodiscard]] State state() const { return capture_state; }
  [[nodiscard]] bool listening() const { return capture_state == State::Listening; }
  [[nodiscard]] int action() const { return target_action; }
  [[nodiscard]] const std::optional<input::AnyInput> &pending() const {
    return pending_binding;
  }
  [[nodiscard]] const std::vector<int> &conflicts() const {
    return conflicting_actions;
  }

  // One captured input, from poll() or from a test / a game's own device.
  State feed(const input::AnyInput &binding, Mapping &mapping,
             Policy policy = Policy::Refuse) {
    if (capture_state != State::Listening)
      return capture_state;
    if (const auto *chord = std::get_if<input::KeyChord>(&binding);
        chord && chord->key == keys::ESCAPE) {
      capture_state = State::Cancelled;
      return capture_state;
    }
    pending_binding = binding;
    conflicting_actions = conflicts_for(mapping, target_action, binding);
    if (!conflicting_actions.empty() && policy == Policy::Refuse) {
      capture_state = State::Conflict;
      return capture_state;
    }
    if (policy == Policy::Steal)
      remove_from_conflicts(mapping);
    apply_binding(mapping, target_action, binding);
    capture_state = State::Accepted;
    return capture_state;
  }

  // The player saw the conflict and wants the key anyway.
  State confirm_steal(Mapping &mapping) {
    if (capture_state != State::Conflict || !pending_binding)
      return capture_state;
    remove_from_conflicts(mapping);
    apply_binding(mapping, target_action, *pending_binding);
    conflicting_actions.clear();
    capture_state = State::Accepted;
    return capture_state;
  }

  // Real devices. Keys first, then pad buttons, then a stick pushed past
  // the threshold from neutral -- a stick already held when capture began
  // is the menu navigation that got here, not a choice.
  State poll(Mapping &mapping, Policy policy = Policy::Refuse,
             int gamepad_id = 0) {
    if (capture_state != State::Listening)
      return capture_state;
    if (input::is_key_pressed(keys::ESCAPE))
      return feed(input::KeyChord{keys::ESCAPE}, mapping, policy);
    for (int key : capturable_keys()) {
      if (is_modifier(key) || !input::is_key_pressed(key))
        continue;
      const std::uint8_t mods = input::get_current_modifiers();
      return feed(mods ? input::KeyChord{key, mods} : input::KeyChord{key},
                  mapping, policy);
    }
    if (const int button = input::get_gamepad_button_pressed(); button > 0)
      return feed(static_cast<input::GamepadButton>(button), mapping, policy);
    if (input::is_gamepad_available(gamepad_id)) {
      std::array<float, 6> now{};
      for (int axis = 0; axis < 6; ++axis)
        now[axis] = input::get_gamepad_axis_mvt(
            gamepad_id, static_cast<input::GamepadAxis>(axis));
      if (!axes_primed) {
        resting_axes = now;
        axes_primed = true;
        return capture_state;
      }
      for (int axis = 0; axis < 6; ++axis)
        if (std::abs(resting_axes[axis]) < 0.3f && std::abs(now[axis]) > 0.6f)
          return feed(input::GamepadAxisWithDir{
                          static_cast<input::GamepadAxis>(axis),
                          now[axis] < 0.f ? -1 : 1},
                      mapping, policy);
      resting_axes = now;
    }
    return capture_state;
  }

  static const std::vector<int> &capturable_keys() {
    static const std::vector<int> keys_list = [] {
      std::vector<int> out;
      for (int k = keys::A; k <= keys::Z; ++k) out.push_back(k);
      for (int k = keys::ZERO; k <= keys::NINE; ++k) out.push_back(k);
      for (int k : {keys::SPACE, keys::APOSTROPHE, keys::COMMA, keys::MINUS,
                    keys::PERIOD, keys::SLASH, keys::SEMICOLON, keys::EQUAL,
                    keys::LEFT_BRACKET, keys::BACKSLASH, keys::RIGHT_BRACKET,
                    keys::GRAVE, keys::ENTER, keys::TAB, keys::BACKSPACE,
                    keys::INSERT, keys::DELETE_KEY, keys::RIGHT, keys::LEFT,
                    keys::DOWN, keys::UP, keys::PAGE_UP, keys::PAGE_DOWN,
                    keys::HOME, keys::END, keys::CAPS_LOCK, keys::PAUSE})
        out.push_back(k);
      for (int k = keys::F1; k <= keys::F12; ++k) out.push_back(k);
      for (int k = keys::KP_0; k <= keys::KP_EQUAL; ++k) out.push_back(k);
      return out;
    }();
    return keys_list;
  }

 private:
  void remove_from_conflicts(Mapping &mapping) {
    if (!pending_binding)
      return;
    for (int other : conflicting_actions) {
      auto it = mapping.find(other);
      if (it != mapping.end())
        std::erase(it->second, *pending_binding);
    }
  }
  int target_action = -1;
  State capture_state = State::Idle;
  std::optional<input::AnyInput> pending_binding;
  std::vector<int> conflicting_actions;
  std::array<float, 6> resting_axes{};
  bool axes_primed = false;
};

// "Space / Face down" -- every device the action is bound on, using the
// prompts table rather than a per-screen label lookup.
inline std::string binding_labels(const Mapping &mapping, int action) {
  const auto it = mapping.find(action);
  if (it == mapping.end() || it->second.empty())
    return "Unbound";
  std::string out;
  for (const auto &binding : it->second) {
    if (!out.empty())
      out += " / ";
    out += input_prompts::format_binding(binding);
  }
  return out;
}

} // namespace afterhours::key_remap
