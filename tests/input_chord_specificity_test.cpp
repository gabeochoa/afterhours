#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/input_system.h>
#include <cassert>

using afterhours::input;
using Chord = input::KeyChord;

enum Action { Undo, Redo, Type, Save };

static input::ActionDone pressed(Action action, int key, uint8_t mods, bool explicit_mods = true) {
  return input::ActionDone(input::DeviceMedium::Keyboard, 0, action, 1.f, 0.f,
                           key, mods, explicit_mods);
}

static bool fired(const std::vector<input::ActionDone> &done, Action action) {
  for (const auto &d : done)
    if (d.action == action) return true;
  return false;
}

int main() {
  const int Z = 'Z', S = 'S';
  const uint8_t ctrl = Chord::MOD_CTRL, ctrl_shift = Chord::MOD_CTRL | Chord::MOD_SHIFT;

  std::vector<input::ActionDone> both = {pressed(Undo, Z, ctrl), pressed(Redo, Z, ctrl_shift)};
  input::suppress_permissive_duplicates(both);
  assert(!fired(both, Undo) && fired(both, Redo));

  std::vector<input::ActionDone> undo_only = {pressed(Undo, Z, ctrl)};
  input::suppress_permissive_duplicates(undo_only);
  assert(fired(undo_only, Undo));

  std::vector<input::ActionDone> bare = {pressed(Type, Z, 0, false), pressed(Undo, Z, ctrl)};
  input::suppress_permissive_duplicates(bare);
  assert(!fired(bare, Type) && fired(bare, Undo));

  std::vector<input::ActionDone> other_key = {pressed(Save, S, ctrl), pressed(Redo, Z, ctrl_shift)};
  input::suppress_permissive_duplicates(other_key);
  assert(fired(other_key, Save) && fired(other_key, Redo));

  auto no_buttons = [](input::GamepadID, input::GamepadButton) { return 0.f; };
  auto no_axes = [](input::GamepadID, input::GamepadAxisWithDir) { return 0.f; };
  auto cmd_held = [](int key) {
    return key == afterhours::keys::LEFT_SUPER || key == 'B';
  };
  input::ValidInputs cmd_b = {input::AnyInput{Chord{'B', Chord::MOD_SUPER}}};
  auto hit = input::check_single_action_impl(0, cmd_b, cmd_held, no_buttons, no_axes);
  assert(hit.value == 1.f && hit.matched_key == 'B');

  auto cmd_released = [](int key) { return key == 'B'; };
  auto miss = input::check_single_action_impl(0, cmd_b, cmd_released, no_buttons, no_axes);
  assert(miss.value == 0.f);

  // Binding order can't hide a chord claim: a tied gamepad button or
  // bare key listed first would otherwise let the bare action fire too.
  auto ctrl_z = [](int key) {
    return key == afterhours::keys::LEFT_CONTROL || key == 'Z';
  };
  auto button_down = [](input::GamepadID, input::GamepadButton) { return 1.f; };
  for (const input::ValidInputs &bindings : {
           input::ValidInputs{input::GamepadButton{7}, Chord{'Z', ctrl}},
           input::ValidInputs{Chord{'Z'}, Chord{'Z', ctrl}}}) {
    const auto tied =
        input::check_single_action_impl(0, bindings, ctrl_z, button_down, no_axes);
    assert(tied.medium == input::DeviceMedium::Keyboard);
    assert(tied.matched_explicit && tied.matched_modifiers == ctrl);
    std::vector<input::ActionDone> fired = {
        input::ActionDone(tied.medium, 0, Undo, tied.value, 0.f,
                          tied.matched_key, tied.matched_modifiers,
                          tied.matched_explicit),
        pressed(Type, Z, 0, false)};
    input::suppress_permissive_duplicates(fired);
    assert(!std::ranges::any_of(fired, [](const auto &d) { return d.action == Type; }));
  }

  // The more-modified chord claims the key when both match, and a bare
  // key does not displace a tied button: only a chord has a claim to make,
  // and a bare match could be suppressed where the button would survive.
  auto ctrl_shift_z = [](int key) {
    return key == afterhours::keys::LEFT_CONTROL ||
           key == afterhours::keys::LEFT_SHIFT || key == 'Z';
  };
  const input::ValidInputs both_chords{Chord{'Z', ctrl},
                                       Chord{'Z', ctrl_shift}};
  const auto specific = input::check_single_action_impl(
      0, both_chords, ctrl_shift_z, no_buttons, no_axes);
  assert(specific.matched_explicit &&
         specific.matched_modifiers == ctrl_shift);
  const input::ValidInputs button_then_bare{input::GamepadButton{7},
                                            Chord{'Z'}};
  const auto bare_tie = input::check_single_action_impl(
      0, button_then_bare, ctrl_z, button_down, no_axes);
  assert(bare_tie.medium == input::DeviceMedium::GamepadButton);
  return 0;
}
