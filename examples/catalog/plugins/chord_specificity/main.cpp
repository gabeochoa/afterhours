#include <cstdio>
#include <string>

#define AFTER_HOURS_EXAMPLE_TEST_INPUT
#include "../../../example_helper.h"
#include "../../../../src/plugins/input_system.h"

using namespace afterhours;
using namespace afterhours::examples;
namespace inj = testing::input_injector;

enum Action { Undo, Redo };

static std::string fired() {
  auto collector = input::get_input_collector();
  for (const auto &done : collector.inputs_pressed())
    return done.action == Undo ? "Undo" : "Redo";
  return "nothing";
}

static void press_z(bool shift) {
  inj::reset_all();
  inj::set_key_down(keys::LEFT_CONTROL);
  if (shift) inj::set_key_down(keys::LEFT_SHIFT);
  inj::set_key_down(keys::Z);
  inj::reset_frame();
}

int main() {
  using Chord = input::KeyChord;
  testing::platform_input::set_test_mode(true);
  input::add_singleton_components(
      EntityHelper::createEntity(),
      {{Undo, {Chord{keys::Z, Chord::MOD_CTRL}}},
       {Redo, {Chord{keys::Z, Chord::MOD_CTRL | Chord::MOD_SHIFT}}}});

  Checks checks;
  auto systems = update_systems<input::InputSystem>();

  press_z(false);
  run_frames(systems, 1);
  const std::string ctrl_z = fired();
  const auto pressed_after_ctrl_z =
      input::get_input_collector().inputs_pressed().size();

  press_z(true);
  run_frames(systems, 1);
  const std::string ctrl_shift_z = fired();
  const auto pressed_after_ctrl_shift_z =
      input::get_input_collector().inputs_pressed().size();

  std::printf("Ctrl+Z fires %s, Ctrl+Shift+Z fires %s\n", ctrl_z.c_str(),
              ctrl_shift_z.c_str());
  checks.check(ctrl_z == "Undo", "Ctrl+Z fires Undo");
  checks.check(ctrl_shift_z == "Redo", "Ctrl+Shift+Z fires Redo");
  checks.check(pressed_after_ctrl_z == 1, "Ctrl+Z records one press");
  checks.check(pressed_after_ctrl_shift_z == 1,
               "Ctrl+Shift+Z records one press");
  return checks.finish("chord_specificity");
}
