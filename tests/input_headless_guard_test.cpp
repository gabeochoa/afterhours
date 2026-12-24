// input_headless_guard_test.cpp
// The raylib input arm with no window at all, against the real libraylib.
//
// Deliberately never calls InitWindow and links no test doubles: that is the
// DisplayMode::Headless state mailboy crashed in, where every GLFW-backed
// query runs with a null window pointer. Raylib 5.5 on macOS happens to
// survive most of those calls, so a crash is not the assertion here -- focus
// is. IsWindowFocused() answers true with no window, which latches the
// layered collector's "seen focus" and then cancels held input on the next
// frame that answers false. The rest pins the empty state, and that injected
// input still answers and still collects, because a guard placed ahead of
// the injector would take headless testing down with the hardware.

#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/input_system.h>

#include <cstdio>

using namespace afterhours;
namespace inj = afterhours::testing::input_injector;
namespace test_input = afterhours::testing::test_input;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(e) check((e), #e, __LINE__)

enum Action { KeyAction = 1, PadButton = 2, PadAxis = 3, MouseMove = 4 };

static bool has(const std::vector<input::ActionDone> &v, int action) {
  for (const auto &a : v)
    if (a.action == action)
      return true;
  return false;
}

int main() {
  printf("=== headless raylib input guard ===\n\n");
  CHECK(!raylib::IsWindowReady());
  test_input::reset_all();
  test_input::detail::test_mode = false;

  const auto button =
      static_cast<input::GamepadButton>(gamepad_buttons::RIGHT_FACE_DOWN);
  const auto axis = static_cast<input::GamepadAxis>(gamepad_axes::LEFT_X);

  // Every query in the raylib arm, hardware path (test mode off, nothing
  // injected). A button with no window is up, not stuck: down/pressed/
  // released all false would leave release-edge callers waiting forever.
  auto pos = input::get_mouse_position();
  CHECK(pos.x == 0.f && pos.y == 0.f);
  auto delta = input::get_mouse_delta();
  CHECK(delta.x == 0.f && delta.y == 0.f);
  CHECK(input::is_mouse_button_up(0));
  CHECK(!input::is_mouse_button_down(0));
  CHECK(!input::is_mouse_button_pressed(0));
  CHECK(!input::is_mouse_button_released(0));
  CHECK(!input::is_gamepad_available(0));
  CHECK(!input::is_window_focused());
  CHECK(!input::is_key_pressed(keys::J));
  CHECK(!input::is_key_pressed_repeat(keys::J));
  CHECK(!input::is_key_down(keys::J));
  CHECK(!input::peek_key_down(keys::J));
  CHECK(input::get_char_pressed() == 0);
  CHECK(input::get_mouse_wheel_move() == 0.f);
  auto wheel = input::get_mouse_wheel_move_v();
  CHECK(wheel.x == 0.f && wheel.y == 0.f);
  CHECK(input::get_gamepad_axis_mvt(0, axis) == 0.f);
  CHECK(!input::is_gamepad_button_pressed(0, button));
  CHECK(!input::is_gamepad_button_down(0, button));
  CHECK(input::get_gamepad_name(0).empty());
  CHECK(input::get_gamepad_axis_count(0) == 0);
  CHECK(input::get_gamepad_button_pressed() == 0);
  input::set_gamepad_mappings("");
  input::try_load_gamepad_mappings();

  EntityCollection collection;
  Entity &entity = collection.createEntity();
  collection.merge_entity_arrays();
  input::InputCollector collector;
  input::ProvidesMaxGamepadID gamepads;
  input::ProvidesInputMapping mapper{{
      {KeyAction, {input::KeyChord{keys::J}}},
      {PadButton, {button}},
      {PadAxis, {input::GamepadAxisWithDir{axis, 1}}},
      {MouseMove, {input::MouseAxisWithDir{input::MouseAxis::X, 1}}},
  }};
  input::InputSystem system;
  auto tick = [&] {
    system.for_each_with(entity, collector, gamepads, mapper, 1.f / 60.f);
  };
  auto frame = [&] {
    inj::reset_frame();
    tick();
  };

  frame();
  CHECK(collector.inputs.empty());
  CHECK(collector.inputs_pressed.empty());
  CHECK(collector.inputs_pressed_repeat.empty());

  // Injected key and pad, test mode still off: the injector answers ahead of
  // the guarded hardware call, and the real collector collects both.
  inj::set_key_down(keys::J);
  inj::set_gamepad_available(0, true);
  inj::set_gamepad_button_down(0, gamepad_buttons::RIGHT_FACE_DOWN);
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.8f);
  frame();
  CHECK(has(collector.inputs_pressed, KeyAction));
  CHECK(has(collector.inputs, KeyAction));
  CHECK(has(collector.inputs_pressed, PadButton));
  CHECK(has(collector.inputs, PadButton));
  CHECK(has(collector.inputs_pressed, PadAxis));
  CHECK(has(collector.inputs, PadAxis));
  CHECK(!has(collector.inputs, MouseMove));
  CHECK(input::is_gamepad_available(0));
  CHECK(!input::is_gamepad_available(1));
  CHECK(!input::is_window_focused());

  // The injected pad has no hardware identity to report.
  CHECK(input::get_gamepad_name(0).empty());
  CHECK(input::get_gamepad_axis_count(0) == 0);

  // Test mode is where the mouse injector answers; the guard sits behind it.
  test_input::detail::test_mode = true;
  inj::reset_frame();
  test_input::set_mouse_position(100.f, 50.f);
  test_input::set_mouse_position(160.f, 50.f);
  inj::set_mouse_wheel(0.f, -2.f);
  test_input::push_char('x');
  pos = input::get_mouse_position();
  CHECK(pos.x == 160.f && pos.y == 50.f);
  CHECK(input::get_mouse_wheel_move() == -2.f);
  CHECK(input::get_char_pressed() == 'x');
  tick();
  CHECK(has(collector.inputs, MouseMove));
  CHECK(has(collector.inputs, KeyAction));
  test_input::detail::test_mode = false;
  test_input::reset_all();

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
