#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/input_system.h>
#include "input_raylib_unused_stubs.h"
#include <cassert>

namespace {
bool space_down = false, space_edge = false;
float stick_x = 0;
}
namespace raylib {
Vector2 GetMouseDelta() { return {}; }
bool IsGamepadAvailable(int id) { return id <= 1; }
bool IsKeyPressed(int key) { return key == afterhours::keys::SPACE && space_edge; }
bool IsKeyPressedRepeat(int) { return false; }
bool IsKeyDown(int key) { return key == afterhours::keys::SPACE && space_down; }
bool IsMouseButtonDown(int) { return false; }
bool IsGamepadButtonPressed(int, int) { return false; }
bool IsGamepadButtonDown(int, int) { return false; }
float GetGamepadAxisMovement(int pad, int axis) { return pad == 1 && axis == 0 ? stick_x : 0; }
}

enum class Action { Left, Drop };

int main() {
  using namespace afterhours;
  assert(!input::is_held(Action::Drop));

  Entity &entity = EntityHelper::createPermanentEntity();
  input::add_singleton_components(
      entity, std::map<Action, input::ValidInputs>{
                  {Action::Left, {input::GamepadAxisWithDir{static_cast<input::GamepadAxis>(0), -1}}},
                  {Action::Drop, {input::KeyChord{keys::SPACE}}}});
  input::InputSystem system;
  auto frame = [&] {
    system.for_each_with(entity, entity.get<input::InputCollector>(),
                         entity.get<input::ProvidesMaxGamepadID>(),
                         entity.get<input::ProvidesInputMapping>(), 1.f / 60.f);
  };

  frame();
  assert(!input::is_held(Action::Drop) && !input::is_pressed(Action::Drop));

  space_down = space_edge = true;
  frame();
  assert(input::is_held(Action::Drop) && input::is_pressed(Action::Drop));
  assert(!input::is_held(Action::Left));

  space_edge = false;
  frame();
  assert(input::is_held(Action::Drop) && !input::is_pressed(Action::Drop));

  stick_x = -0.9f;
  frame();
  assert(input::is_held(Action::Left));

  // A tap that starts and ends between collections is pressed without
  // being held. It's still input, in both collectors.
  stick_x = 0.f;
  space_down = space_edge = false;
  frame();
  assert(entity.get<input::InputCollector>().since_last_input > 0.f);
  space_edge = true;
  frame();
  assert(input::is_pressed(Action::Drop) && !input::is_held(Action::Drop));
  assert(entity.get<input::InputCollector>().activity.any);
  assert(entity.get<input::InputCollector>().since_last_input == 0.f);

  enum class Layer { Main };
  input::InputCollector layered_collector;
  input::ProvidesMaxGamepadID layered_pads;
  ProvidesLayeredInputMapping<Layer> layered_mapper;
  layered_mapper.set_binding(Layer::Main, static_cast<int>(Action::Drop),
                             {input::KeyChord{keys::SPACE}});
  layered_mapper.set_active_layer(Layer::Main);
  LayeredInputSystem<Layer> layered_system;
  space_edge = false;
  layered_system.for_each_with(entity, layered_collector, layered_pads,
                               layered_mapper, 1.f / 60.f);
  assert(layered_collector.since_last_input > 0.f);
  space_edge = true;
  layered_system.for_each_with(entity, layered_collector, layered_pads,
                               layered_mapper, 1.f / 60.f);
  assert(!layered_collector.inputs_pressed.empty() &&
         layered_collector.inputs.empty());
  assert(layered_collector.since_last_input == 0.f);
  return 0;
}
