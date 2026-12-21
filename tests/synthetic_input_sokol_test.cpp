// Hanabi #172, sokol arm: the Metal readers consult the same runtime-armed
// injector as raylib, with no e2e macro and no window. The boundary itself
// is proved against doubled hardware in synthetic_input_test; this one only
// has to show this backend's readers are wired to it.
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
#error "this test is the non-e2e proof; do not compile it with the e2e macro"
#endif
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/input_system.h>

#include <cstdio>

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

int main() {
  std::printf("=== synthetic input on sokol, no e2e macro ===\n\n");
  CHECK(!synth::post(synth::MouseWheel{0.f, -1.f}));
  synth::arm();
  CHECK(synth::begin_frame());
  CHECK(synth::post(synth::MouseMove{120.f, 80.f}));
  CHECK(synth::post(synth::MouseWheel{0.f, -1.f, WheelDeltaKind::Precise}));
  CHECK(synth::post(synth::MouseButton{0, true}));
  CHECK(input::get_mouse_position().x == 120.f);
  CHECK(input::get_mouse_wheel_move() == -1.f);
  CHECK(input::get_mouse_wheel_kind() == WheelDeltaKind::Precise);
  CHECK(graphics::get_mouse_wheel_move() == -1.f);
  CHECK(input::is_mouse_button_pressed(0));
  CHECK(input::is_mouse_button_down(0));
  CHECK(!input::is_mouse_button_up(0));
  CHECK(!input::is_window_focused());
  // Metal has no gamepad of its own, so an armed pad is the only one.
  CHECK(synth::post(synth::GamepadConnection{0, true}));
  CHECK(synth::post(synth::GamepadAxis{0, 0, -0.5f}));
  CHECK(input::is_gamepad_available(0));
  CHECK(input::get_gamepad_axis_mvt(0, 0) == -0.5f);
  CHECK(synth::post(synth::KeyTap{keys::S}));
  CHECK(synth::begin_frame());
  CHECK(input::is_key_pressed(keys::S));
  CHECK(graphics::is_key_pressed(keys::S));
  CHECK(synth::post_text("m"));
  CHECK(graphics::get_char_pressed() == 'm');
  synth::disarm();
  CHECK(!input::is_gamepad_available(0));
  std::printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
