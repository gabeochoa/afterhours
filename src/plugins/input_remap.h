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
    action_ = action;
    state_ = State::Listening;
    pending_.reset();
    conflicts_.clear();
    axes_primed_ = false;
  }
  void cancel() { state_ = State::Cancelled; }
  void reset() { state_ = State::Idle; }
  void keep_listening() {
    pending_.reset();
    conflicts_.clear();
    state_ = State::Listening;
    axes_primed_ = false;
  }

  [[nodiscard]] State state() const { return state_; }
  [[nodiscard]] bool listening() const { return state_ == State::Listening; }
  [[nodiscard]] int action() const { return action_; }
  [[nodiscard]] const std::optional<input::AnyInput> &pending() const {
    return pending_;
  }
  [[nodiscard]] const std::vector<int> &conflicts() const {
    return conflicts_;
  }

  // One captured input, from poll() or from a test / a game's own device.
  State feed(const input::AnyInput &binding, Mapping &mapping,
             Policy policy = Policy::Refuse) {
    if (state_ != State::Listening)
      return state_;
    if (const auto *chord = std::get_if<input::KeyChord>(&binding);
        chord && chord->key == keys::ESCAPE) {
      state_ = State::Cancelled;
      return state_;
    }
    pending_ = binding;
    conflicts_ = conflicts_for(mapping, action_, binding);
    if (!conflicts_.empty() && policy == Policy::Refuse) {
      state_ = State::Conflict;
      return state_;
    }
    if (policy == Policy::Steal)
      remove_from_conflicts(mapping);
    apply_binding(mapping, action_, binding);
    state_ = State::Accepted;
    return state_;
  }

  // The player saw the conflict and wants the key anyway.
  State confirm_steal(Mapping &mapping) {
    if (state_ != State::Conflict || !pending_)
      return state_;
    remove_from_conflicts(mapping);
    apply_binding(mapping, action_, *pending_);
    conflicts_.clear();
    state_ = State::Accepted;
    return state_;
  }

  // Real devices. Keys first, then pad buttons, then a stick pushed past
  // the threshold from neutral -- a stick already held when capture began
  // is the menu navigation that got here, not a choice.
  State poll(Mapping &mapping, Policy policy = Policy::Refuse,
             int gamepad_id = 0) {
    if (state_ != State::Listening)
      return state_;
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
      if (!axes_primed_) {
        axes_ = now;
        axes_primed_ = true;
        return state_;
      }
      for (int axis = 0; axis < 6; ++axis)
        if (std::abs(axes_[axis]) < 0.3f && std::abs(now[axis]) > 0.6f)
          return feed(input::GamepadAxisWithDir{
                          static_cast<input::GamepadAxis>(axis),
                          now[axis] < 0.f ? -1 : 1},
                      mapping, policy);
      axes_ = now;
    }
    return state_;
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
    if (!pending_)
      return;
    for (int other : conflicts_) {
      auto it = mapping.find(other);
      if (it != mapping.end())
        std::erase(it->second, *pending_);
    }
  }
  int action_ = -1;
  State state_ = State::Idle;
  std::optional<input::AnyInput> pending_;
  std::vector<int> conflicts_;
  std::array<float, 6> axes_{};
  bool axes_primed_ = false;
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
