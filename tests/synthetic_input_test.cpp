// Hanabi #172: synthetic input in a build with NO e2e macro.
//
// The raylib functions below are doubles, as in mouse_press_edge_test, so
// "hardware" can be put somewhere specific and the boundary proved both
// ways: disarmed readers answer from it and post() refuses, armed readers
// answer from the driver alone. A test that only ever saw false from a
// windowless backend could not tell suppression from absence.
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
#error "this test is the non-e2e proof; do not compile it with the e2e macro"
#endif

#define FMT_HEADER_ONLY
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/input_system.h>
#include "input_raylib_unused_stubs.h"

#include <cmath>
#include <cstdio>
#include <limits>

using namespace afterhours;
namespace synth = afterhours::synthetic_input;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  ++checks_run;
  if (cond)
    ++checks_passed;
  else
    std::fprintf(stderr, "  FAIL: %s (line %d)\n", expr, line);
}
#define CHECK(expr) check((expr), #expr, __LINE__)

// The doubled hardware. Deliberately somewhere else, holding something
// else, than every synthetic gesture below.
namespace {
struct Hardware {
  float x = 11.f, y = 13.f;
  float wheel_x = 2.f, wheel_y = 3.f;
  bool mouse[8] = {};
  bool key_down[512] = {};
  int char_pressed = 'h';
  int key_pressed = 0;
  bool gamepad = true;
};
Hardware hw;
} // namespace

namespace raylib {
Vector2 GetMouseDelta() { return {1.f, 1.f}; }
Vector2 GetMousePosition() { return {hw.x, hw.y}; }
int GetRenderWidth() { return 800; }
int GetRenderHeight() { return 600; }
bool IsGamepadAvailable(int) { return hw.gamepad; }
void BeginDrawing() {}
void EndDrawing() {}
bool IsKeyPressed(int key) { return key == keys::H; }
bool IsKeyPressedRepeat(int key) { return key == keys::H; }
bool IsKeyReleased(int key) { return key == keys::H; }
bool IsKeyDown(int key) {
  return key >= 0 && key < 512 && hw.key_down[key];
}
int GetCharPressed() { return hw.char_pressed; }
int GetKeyPressed() { return hw.key_pressed; }
bool IsMouseButtonDown(int b) { return b >= 0 && b < 8 && hw.mouse[b]; }
bool IsMouseButtonUp(int b) { return !IsMouseButtonDown(b); }
bool IsMouseButtonPressed(int b) { return b == 0 && hw.mouse[0]; }
bool IsMouseButtonReleased(int) { return false; }
float GetMouseWheelMove() { return hw.wheel_y; }
Vector2 GetMouseWheelMoveV() { return {hw.wheel_x, hw.wheel_y}; }
bool IsGamepadButtonPressed(int, int) { return true; }
bool IsGamepadButtonDown(int, int) { return true; }
float GetGamepadAxisMovement(int, int) { return 0.25f; }
const char *GetGamepadName(int) { return "real controller"; }
int GetGamepadAxisCount(int) { return 4; }
int GetGamepadButtonPressed() { return 9; }
} // namespace raylib

int main() {
  std::printf("=== synthetic input, no e2e macro ===\n\n");
  Entity &res = EntityHelper::createPermanentEntity();
  res.addComponent<window_manager::ProvidesCurrentResolution>(
      window_manager::Resolution{800, 600});
  EntityHelper::registerSingleton<window_manager::ProvidesCurrentResolution>(
      res);
  hw.mouse[0] = true;
  hw.key_down[keys::H] = true;
  input_test_window_focused() = true;

  // --- Disarmed: hardware alone, and no way in but arm() -----------------
  CHECK(!synth::armed());
  CHECK(!synth::begin_frame());
  CHECK(!synth::post(synth::MouseWheel{0.f, -9.f}));
  CHECK(!synth::post(synth::MouseClick{400.f, 300.f, 0}));
  CHECK(!synth::post(synth::KeyTap{keys::S}));
  CHECK(!synth::post_text("nope"));
  CHECK(input::get_mouse_position().x == 11.f);
  CHECK(input::get_mouse_wheel_move() == 3.f);
  CHECK(input::is_key_down(keys::H));
  CHECK(input::is_window_focused());
  CHECK(graphics::get_char_pressed() == 'h');
  CHECK(input::get_gamepad_name(0) == "real controller");

  // Even writing the low-level state by hand does not reach a reader in an
  // ordinary build. The e2e build keeps that additive spelling; shipping
  // does not, and arm() drops the stale state rather than firing it.
  synth::injector::set_key_down(keys::S);
  synth::injector::set_mouse_wheel(0.f, -9.f);
  synth::injector::reset_frame();
  CHECK(!input::is_key_pressed(keys::S));
  CHECK(input::get_mouse_wheel_move() == 3.f);

  // --- Armed: the driver alone -------------------------------------------
  synth::arm();
  CHECK(synth::armed());
  CHECK(!input::is_key_pressed(keys::S)); // stale, cleared by arm()
  CHECK(!input::is_key_down(keys::H));    // hardware key suppressed
  CHECK(!input::is_mouse_button_down(0));
  CHECK(!input::is_window_focused());
  CHECK(input::get_mouse_wheel_move() == 0.f);
  CHECK(!input::is_gamepad_available(0));

  CHECK(synth::begin_frame());
  CHECK(synth::post(synth::MouseMove{400.f, 300.f}));
  CHECK(input::get_mouse_position().x == 400.f);
  CHECK(graphics::get_mouse_position().y == 300.f);
  CHECK(input::get_mouse_delta().x == 0.f); // first position, no previous
  CHECK(synth::post(synth::MouseMove{412.f, 290.f}));
  CHECK(input::get_mouse_delta().x == 12.f);
  CHECK(input::get_mouse_delta().y == -10.f);
  CHECK(input::get_mouse_delta().x == 12.f); // stable within the frame

  // Wheel: precise kind, every reader in the frame, spent once read.
  CHECK(synth::post(
      synth::MouseWheel{0.f, -4.f, WheelDeltaKind::Precise}));
  CHECK(input::get_mouse_wheel_kind() == WheelDeltaKind::Precise);
  CHECK(input::get_mouse_wheel_move_v().y == -4.f);
  CHECK(graphics::get_mouse_wheel_move() == -4.f);
  CHECK(synth::begin_frame());
  CHECK(input::get_mouse_wheel_move() == 0.f);

  // Hanabi #407: an unread wheel survives one reset, for a handler that
  // runs before the driver, and only one.
  CHECK(synth::post(synth::MouseWheel{1.f, -2.f}));
  CHECK(synth::begin_frame());
  CHECK(input::get_mouse_wheel_move_v().x == 1.f);
  CHECK(synth::begin_frame());
  CHECK(input::get_mouse_wheel_move() == 0.f);
  CHECK(synth::post(synth::MouseWheel{0.f, -2.f}));
  CHECK(synth::begin_frame());
  CHECK(synth::begin_frame());
  CHECK(input::get_mouse_wheel_move() == 0.f); // never read, still dropped

  // --- A held drag, off the element and back ------------------------------
  CHECK(synth::post(synth::MouseButton{0, true}));
  CHECK(input::is_mouse_button_pressed(0));
  CHECK(graphics::is_mouse_button_pressed(0)); // multi-reader edge
  CHECK(input::is_mouse_button_down(0));
  CHECK(synth::post(synth::MouseButton{0, true})); // no new edge invented
  CHECK(synth::begin_frame());
  CHECK(!input::is_mouse_button_pressed(0)); // read, so not re-raised
  CHECK(synth::post(synth::MouseMove{900.f, 700.f}));
  CHECK(input::is_mouse_button_down(0)); // held wherever the cursor went
  CHECK(synth::post(synth::MouseButton{0, false}));
  CHECK(input::is_mouse_button_released(0));
  CHECK(input::is_mouse_button_up(0));

  // Right and middle carry their own edges.
  CHECK(synth::begin_frame());
  CHECK(synth::post(synth::MouseButton{1, true}));
  CHECK(synth::post(synth::MouseButton{2, true}));
  CHECK(input::is_mouse_button_pressed(1));
  CHECK(input::is_mouse_button_pressed(2));
  CHECK(!input::is_mouse_button_pressed(0));
  CHECK(synth::post(synth::MouseButton{1, false}));
  CHECK(synth::post(synth::MouseButton{2, false}));
  CHECK(input::is_mouse_button_released(1));
  CHECK(input::is_mouse_button_released(2));

  // A click presses and releases on the following frame.
  CHECK(synth::begin_frame());
  CHECK(synth::post(synth::MouseClick{50.f, 60.f, 0}));
  CHECK(input::get_mouse_position().x == 50.f);
  CHECK(input::is_mouse_button_down(0));
  CHECK(synth::begin_frame());
  CHECK(synth::begin_frame());
  CHECK(!input::is_mouse_button_down(0));

  // --- Keys, chords and text ----------------------------------------------
  CHECK(synth::post(synth::Key{keys::LEFT_SHIFT, true, true}));
  CHECK(input::is_key_down(keys::LEFT_SHIFT));
  CHECK(!input::is_key_pressed(keys::LEFT_SHIFT)); // held is not a press
  CHECK(synth::post(synth::KeyTap{keys::S}));
  CHECK(!input::is_key_pressed(keys::S)); // the queue's one-frame delay
  CHECK(synth::begin_frame());
  CHECK(input::is_key_pressed(keys::S));
  CHECK(graphics::is_key_pressed(keys::S));
  CHECK(input::is_key_pressed_repeat(keys::S));
  CHECK(graphics::get_key_pressed() == keys::S);
  CHECK(synth::begin_frame());
  CHECK(!input::is_key_pressed(keys::S));
  CHECK(graphics::is_key_released(keys::S));
  CHECK(synth::post(synth::Key{keys::LEFT_SHIFT, false}));
  CHECK(!input::is_key_down(keys::LEFT_SHIFT));

  CHECK(synth::post_text("a\xc3\xa9z")); // a, e-acute, z
  CHECK(input::get_char_pressed() == 'a');
  CHECK(graphics::get_char_pressed() == 0xE9);
  CHECK(input::get_char_pressed() == 'z');
  CHECK(input::get_char_pressed() == 0);

  // --- Pinch and gamepad ----------------------------------------------------
  CHECK(synth::post(synth::Pinch{0.02f}));
  CHECK(input::is_pinching());
  CHECK(std::fabs(input::get_pinch_delta() - 0.02f) < 1e-6f);
  CHECK(input::get_pinch_delta() == 0.f); // drained, like the hardware one

  CHECK(!synth::post(synth::GamepadButton{0, 7, true})); // not connected
  CHECK(synth::post(synth::GamepadConnection{0, true}));
  CHECK(input::is_gamepad_available(0));
  CHECK(synth::post(synth::GamepadButton{
      0, raylib::GAMEPAD_BUTTON_RIGHT_FACE_DOWN, true}));
  CHECK(synth::post(synth::GamepadAxis{0, 0, 2.5f}));
  CHECK(input::get_gamepad_axis_mvt(0, raylib::GAMEPAD_AXIS_LEFT_X) == 1.f);
  CHECK(synth::begin_frame());
  CHECK(input::is_gamepad_button_pressed(
      0, raylib::GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
  CHECK(input::is_gamepad_button_down(
      0, raylib::GAMEPAD_BUTTON_RIGHT_FACE_DOWN));
  CHECK(input::get_gamepad_name(0) == "synthetic");
  CHECK(input::get_gamepad_axis_count(0) == 6);
  CHECK(input::get_gamepad_button_pressed() ==
        raylib::GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
  CHECK(synth::post(synth::GamepadConnection{0, false}));
  CHECK(!input::is_gamepad_available(0));

  // --- Gestures no backend could produce are refused ----------------------
  const float nan = std::numeric_limits<float>::quiet_NaN();
  CHECK(!synth::post(synth::MouseMove{nan, 0.f}));
  CHECK(!synth::post(synth::MouseWheel{0.f, nan}));
  CHECK(!synth::post(synth::MouseButton{7, true}));
  CHECK(!synth::post(synth::MouseClick{0.f, 0.f, 3}));
  CHECK(!synth::post(synth::KeyTap{0}));
  CHECK(!synth::post(synth::Key{9000, true}));
  CHECK(!synth::post(synth::TextCodepoint{0xD800}));
  CHECK(!synth::post(synth::Pinch{nan}));
  CHECK(!synth::post(synth::GamepadConnection{99, true}));
  CHECK(!synth::post_text("\xff"));
  CHECK(input::get_mouse_position().x == 50.f); // nothing above landed

  // --- Disarm leaves nothing held -------------------------------------------
  CHECK(synth::post(synth::MouseButton{0, true}));
  CHECK(synth::post(synth::Key{keys::S, true, true}));
  CHECK(synth::post(synth::MouseWheel{0.f, -5.f}));
  CHECK(synth::post_text("x"));
  synth::disarm();
  CHECK(!synth::armed());
  CHECK(input::get_mouse_position().x == 11.f); // hardware again
  CHECK(input::get_mouse_wheel_move() == 3.f);
  CHECK(!input::is_key_down(keys::S));
  CHECK(input::is_key_down(keys::H));
  CHECK(graphics::get_char_pressed() == 'h');
  CHECK(input::is_window_focused());

  // A nested scope does not hand the window back early.
  {
    synth::ScopedArm outer;
    CHECK(synth::armed());
    {
      synth::ScopedArm inner;
      CHECK(synth::armed());
    }
    CHECK(synth::armed());
  }
  CHECK(!synth::armed());

  std::printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
