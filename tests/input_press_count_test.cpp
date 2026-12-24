// Hardware doubled for exact press, held, and pad control; collector is real.

#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/input_system.h>
#include "input_raylib_unused_stubs.h"

#include <cstdio>
#include <set>

using namespace afterhours;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(e) check((e), #e, __LINE__)

namespace {
std::set<int> keys_down, keys_pressed, keys_repeat;
std::set<int> pad_down, pad_pressed;
bool pad_connected = true;
float stick_x = 0.f;
float mouse_dx = 0.f, mouse_dy = 0.f;
} // namespace

namespace raylib {
Vector2 GetMouseDelta() { return {mouse_dx, mouse_dy}; }
bool IsGamepadAvailable(int id) { return pad_connected && id == 0; }
bool IsKeyPressed(int key) { return keys_pressed.contains(key); }
bool IsKeyPressedRepeat(int key) { return keys_repeat.contains(key); }
bool IsKeyDown(int key) { return keys_down.contains(key); }
bool IsMouseButtonDown(int) { return false; }
bool IsGamepadButtonPressed(int, int button) {
  return pad_pressed.contains(button);
}
bool IsGamepadButtonDown(int, int button) { return pad_down.contains(button); }
float GetGamepadAxisMovement(int, int axis) { return axis == 0 ? stick_x : 0; }
} // namespace raylib

enum Action { Hit = 1, Type = 2, Undo = 3 };
enum struct Layer { Game };

static const input::ActionDone *find(const std::vector<input::ActionDone> &v,
                                     int action) {
  for (const auto &a : v)
    if (a.action == action)
      return &a;
  return nullptr;
}
static int count_of(const std::vector<input::ActionDone> &v, int action) {
  const auto *a = find(v, action);
  return a ? a->press_count : 0;
}
static void clear_hardware() {
  keys_down.clear();
  keys_pressed.clear();
  keys_repeat.clear();
  pad_down.clear();
  pad_pressed.clear();
  stick_x = mouse_dx = mouse_dy = 0.f;
  pad_connected = true;
}
static void press(int key) {
  keys_down.insert(key);
  keys_pressed.insert(key);
}

int main() {
  printf("=== input press_count ===\n\n");
  const auto pad_button =
      static_cast<input::GamepadButton>(gamepad_buttons::RIGHT_FACE_DOWN);
  const input::GamepadAxisWithDir stick_right{
      static_cast<input::GamepadAxis>(0), 1};
  using Chord = input::KeyChord;

  CHECK(input::ActionDone(input::DeviceMedium::Keyboard, 0, Hit, 1.f, 0.f)
            .press_count == 1);

  EntityCollection collection;
  Entity &entity = collection.createEntity();
  collection.merge_entity_arrays();
  input::InputCollector collector;
  input::ProvidesMaxGamepadID gamepads;
  input::ProvidesInputMapping mapper{{}};
  input::InputSystem system;
  auto frame = [&] {
    system.for_each_with(entity, collector, gamepads, mapper, 1.f / 60.f);
  };
  auto bind = [&](input::ValidInputs inputs) {
    mapper.mapping = {{Hit, std::move(inputs)}};
    collector.axis_edges = input::AxisEdges{};
    clear_hardware();
    frame(); // settle the axis edges against a quiet pad
    clear_hardware();
  };

  bind({Chord{keys::J}, Chord{keys::K}});
  press(keys::J);
  press(keys::K);
  frame();
  CHECK(collector.inputs_pressed.size() == 1);
  CHECK(count_of(collector.inputs_pressed, Hit) == 2);
  CHECK(count_of(collector.inputs, Hit) == 2);
  CHECK(find(collector.inputs_pressed, Hit)->amount_pressed == 1.f);
  CHECK(find(collector.inputs_pressed, Hit)->medium ==
        input::DeviceMedium::Keyboard);

  keys_pressed.clear();
  frame();
  CHECK(find(collector.inputs_pressed, Hit) == nullptr);
  CHECK(count_of(collector.inputs, Hit) == 2);
  keys_down.erase(keys::K);
  keys_pressed.insert(keys::J);
  frame();
  CHECK(count_of(collector.inputs_pressed, Hit) == 1);
  CHECK(count_of(collector.inputs, Hit) == 1);

  clear_hardware();
  keys_down = {keys::J, keys::K};
  keys_repeat = {keys::J, keys::K};
  frame();
  CHECK(find(collector.inputs_pressed, Hit) == nullptr);
  CHECK(count_of(collector.inputs_pressed_repeat, Hit) == 2);

  bind({Chord{keys::J}, Chord{keys::J}});
  press(keys::J);
  frame();
  CHECK(count_of(collector.inputs_pressed, Hit) == 1);

  bind({Chord{keys::J}, Chord{keys::J, Chord::MOD_SHIFT}});
  keys_down.insert(keys::LEFT_SHIFT);
  press(keys::J);
  frame();
  CHECK(count_of(collector.inputs_pressed, Hit) == 1);

  bind({Chord{keys::J, Chord::MOD_SHIFT}, Chord{keys::K}});
  press(keys::J);
  press(keys::K);
  frame();
  CHECK(count_of(collector.inputs_pressed, Hit) == 1);
  keys_down.insert(keys::LEFT_SHIFT);
  frame();
  CHECK(count_of(collector.inputs_pressed, Hit) == 2);

  // Explicit chord claims its key from the permissive action.
  mapper.mapping = {{Type, {Chord{keys::Z}}},
                    {Undo, {Chord{keys::Z, Chord::MOD_CTRL}}}};
  collector.axis_edges = input::AxisEdges{};
  clear_hardware();
  keys_down.insert(keys::LEFT_CONTROL);
  press(keys::Z);
  frame();
  CHECK(find(collector.inputs_pressed, Type) == nullptr);
  CHECK(count_of(collector.inputs_pressed, Undo) == 1);

  bind({Chord{keys::J}, pad_button, pad_button});
  press(keys::J);
  pad_down.insert(gamepad_buttons::RIGHT_FACE_DOWN);
  pad_pressed.insert(gamepad_buttons::RIGHT_FACE_DOWN);
  frame();
  CHECK(count_of(collector.inputs_pressed, Hit) == 2);
  CHECK(count_of(collector.inputs, Hit) == 2);

  bind({Chord{keys::J}, stick_right, stick_right});
  press(keys::J);
  stick_x = 0.8f;
  frame();
  CHECK(count_of(collector.inputs_pressed, Hit) == 2);
  keys_pressed.clear();
  frame();
  CHECK(find(collector.inputs_pressed, Hit) == nullptr);
  CHECK(count_of(collector.inputs, Hit) == 2);

  bind({input::MouseAxisWithDir{input::MouseAxis::X, 1},
        input::MouseAxisWithDir{input::MouseAxis::Y, 1}});
  mouse_dx = mouse_dy = 40.f;
  frame();
  CHECK(count_of(collector.inputs_pressed, Hit) == 2);
  mouse_dy = 0.f;
  frame();
  CHECK(count_of(collector.inputs_pressed, Hit) == 1);

  // Past the stack, so overflow is exercised.
  bind({Chord{keys::A}, Chord{keys::B}, Chord{keys::C}, Chord{keys::D},
        Chord{keys::E}, Chord{keys::F}, Chord{keys::G}, Chord{keys::H},
        Chord{keys::J}, Chord{keys::K}, Chord{keys::J}});
  for (int k : {keys::A, keys::B, keys::C, keys::D, keys::E, keys::F,
                keys::G, keys::H, keys::J, keys::K})
    press(k);
  frame();
  CHECK(count_of(collector.inputs_pressed, Hit) == 10);

  clear_hardware();
  input::InputCollector layered;
  ProvidesLayeredInputMapping<Layer> layers{
      {{Layer::Game, {{Hit, {Chord{keys::J}, Chord{keys::K}}}}}},
      Layer::Game};
  LayeredInputSystem<Layer> layered_system;
  press(keys::J);
  press(keys::K);
  layered_system.for_each_with(entity, layered, gamepads, layers, 1.f / 60.f);
  CHECK(count_of(layered.inputs_pressed, Hit) == 2);
  CHECK(count_of(layered.inputs, Hit) == 2);

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
