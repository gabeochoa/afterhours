#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/input_system.h>
#ifdef AFTER_HOURS_USE_RAYLIB
#include "input_raylib_unused_stubs.h"
#endif

#include <array>
#include <cstdint>
#include <cstdio>

using afterhours::input;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const char *expr, int line) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    std::fprintf(stderr, "  FAIL: %s (line %d)\n", expr, line);
  }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

// Monotonic frame stamps for the explicit-frame API. The test never
// calls SystemManager::run, so these stamps are the frame clock.
static std::uint64_t test_frame = 0;

#ifdef AFTER_HOURS_USE_RAYLIB
namespace {
bool mouse_down[8] = {};
} // namespace

namespace raylib {
Vector2 GetMouseDelta() { return {}; }

Vector2 GetMousePosition() { return {}; }

int GetRenderWidth() { return 800; }

int GetRenderHeight() { return 600; }

bool IsGamepadAvailable(int) { return false; }

void BeginDrawing() {}

void EndDrawing() {}

bool IsKeyPressed(int) { return false; }

bool IsKeyPressedRepeat(int) { return false; }

bool IsKeyDown(int) { return false; }

int GetCharPressed() { return 0; }

bool IsMouseButtonDown(int button) {
  return button >= 0 && button < 8 && mouse_down[button];
}

bool IsMouseButtonUp(int button) { return !IsMouseButtonDown(button); }

bool IsMouseButtonReleased(int) { return false; }

float GetMouseWheelMove() { return 0.f; }

Vector2 GetMouseWheelMoveV() { return {}; }

bool IsGamepadButtonPressed(int, int) { return false; }

bool IsGamepadButtonDown(int, int) { return false; }

float GetGamepadAxisMovement(int, int) { return 0.f; }
} // namespace raylib

static void reset_edges() {
  for (bool &down : mouse_down) down = false;
  input::reset_mouse_button_edges();
  input::update_mouse_button_edges(++test_frame);
}
#else
static void reset_edges() {
  input::reset_mouse_button_edges();
  input::update_mouse_button_edges(++test_frame);
}
#endif

static void check_state_unit() {
  input::MouseButtonEdgeState state;
  std::array<bool, input::MAX_MOUSE_BUTTONS> down{};
  down[0] = true;

  state.sample(1, down);
  CHECK(state.pressed(1, 0));
  CHECK(state.pressed(1, 0));
  CHECK(state.down(0));
  CHECK(!state.pressed(1, 1));
  CHECK(!state.pressed(1, -1));
  CHECK(!state.pressed(1, 8));

  // A second sample stamped with the same frame is a no-op, even
  // when the hardware state changed in between.
  down[0] = false;
  state.sample(1, down);
  CHECK(state.pressed(1, 0));
  CHECK(state.down(0));

  // The edge only answers for its stamped frame: later frames see
  // no press even though nobody sampled again.
  CHECK(!state.pressed(2, 0));
  CHECK(!state.pressed(9, 0));

  // Held into the next sampled frame: no second press.
  down[0] = true;
  state.sample(2, down);
  CHECK(!state.pressed(2, 0));
  CHECK(state.down(0));

  // Release, then a fresh press is a new edge.
  down[0] = false;
  state.sample(3, down);
  CHECK(!state.pressed(3, 0));
  down[0] = true;
  state.sample(4, down);
  CHECK(state.pressed(4, 0));
  CHECK(!state.pressed(5, 0));

  // Reset drops the latch; the next sample starts from all-up.
  state.reset();
  CHECK(!state.pressed(4, 0));
  CHECK(!state.down(0));
  down[0] = false;
  state.sample(5, down);
  down[0] = true;
  state.sample(6, down);
  CHECK(state.pressed(6, 0));
}

int main() {
  std::printf("Running mouse press edge tests...\n\n");

  check_state_unit();

  reset_edges();
  CHECK(!input::is_mouse_button_pressed(0));
  CHECK(!input::is_mouse_button_pressed(0));

#ifdef AFTER_HOURS_USE_RAYLIB
  // Press frame: every reader in the frame sees the edge.
  mouse_down[0] = true;
  input::update_mouse_button_edges(++test_frame);
  CHECK(input::is_mouse_button_pressed(0));
  CHECK(input::is_mouse_button_pressed(0));
  CHECK(!input::is_mouse_button_pressed(1));

  // Double update in one frame must not wipe the edge: the repeat
  // is a no-op even after the hardware state flips mid-frame.
  input::update_mouse_button_edges(test_frame);
  CHECK(input::is_mouse_button_pressed(0));
  mouse_down[0] = false;
  input::update_mouse_button_edges(test_frame);
  CHECK(input::is_mouse_button_pressed(0));
  CHECK(input::is_mouse_button_pressed(0));
  mouse_down[0] = true;

  // Held into the next frame: no second press.
  input::update_mouse_button_edges(++test_frame);
  CHECK(!input::is_mouse_button_pressed(0));
  CHECK(!input::is_mouse_button_pressed(0));
  CHECK(input::is_mouse_button_down(0));

  // Reset clears a latched press in its own frame.
  reset_edges();
  mouse_down[0] = true;
  input::update_mouse_button_edges(++test_frame);
  CHECK(input::is_mouse_button_pressed(0));
  input::reset_mouse_button_edges();
  CHECK(!input::is_mouse_button_pressed(0));

  // Paused frames: the press fires in its sample frame, then
  // expires while frames advance with no update at all.
  reset_edges();
  mouse_down[0] = true;
  input::update_mouse_button_edges(++test_frame);
  CHECK(input::is_mouse_button_pressed(0));
  input::advance_mouse_button_frame(++test_frame);
  CHECK(!input::is_mouse_button_pressed(0));
  input::advance_mouse_button_frame(++test_frame);
  input::advance_mouse_button_frame(++test_frame);
  CHECK(!input::is_mouse_button_pressed(0));
  CHECK(!input::is_mouse_button_pressed(0));

  // Sampling resumes while the button is still held from before
  // the pause: held, not a new press.
  input::update_mouse_button_edges(++test_frame);
  CHECK(!input::is_mouse_button_pressed(0));
  CHECK(input::is_mouse_button_down(0));

  // A release and re-press that both happen inside the sampling
  // gap are invisible: no phantom press when sampling resumes.
  mouse_down[0] = false;
  input::advance_mouse_button_frame(++test_frame);
  mouse_down[0] = true;
  input::advance_mouse_button_frame(++test_frame);
  input::update_mouse_button_edges(++test_frame);
  CHECK(!input::is_mouse_button_pressed(0));

  // A sampled release followed by a press is a new edge.
  mouse_down[0] = false;
  input::update_mouse_button_edges(++test_frame);
  CHECK(!input::is_mouse_button_pressed(0));
  mouse_down[0] = true;
  input::update_mouse_button_edges(++test_frame);
  CHECK(input::is_mouse_button_pressed(0));
  CHECK(input::is_mouse_button_pressed(0));

  // A caller that skips the press frame sees no phantom press.
  reset_edges();
  mouse_down[0] = true;
  input::update_mouse_button_edges(++test_frame);
  mouse_down[0] = false;
  input::update_mouse_button_edges(++test_frame);
  CHECK(!input::is_mouse_button_pressed(0));
  CHECK(!input::is_mouse_button_pressed(0));

  // Buttons edge independently, including buttons past 0-2.
  reset_edges();
  mouse_down[3] = true;
  mouse_down[7] = true;
  input::update_mouse_button_edges(++test_frame);
  CHECK(input::is_mouse_button_pressed(3));
  CHECK(input::is_mouse_button_pressed(7));
  CHECK(!input::is_mouse_button_pressed(0));
  CHECK(!input::is_mouse_button_pressed(4));
  input::update_mouse_button_edges(test_frame);
  CHECK(input::is_mouse_button_pressed(3));
  input::update_mouse_button_edges(++test_frame);
  CHECK(!input::is_mouse_button_pressed(3));
  CHECK(!input::is_mouse_button_pressed(7));
  CHECK(input::is_mouse_button_down(7));
  CHECK(!input::is_mouse_button_pressed(-1));
  CHECK(!input::is_mouse_button_pressed(8));

  // InputSystem samples at the start of its tick. Ticking it twice
  // in one frame (InputSystem plus LayeredInputSystem, say) keeps
  // the edge; a frame where it does not tick expires the edge.
  reset_edges();
  afterhours::Entity &entity = afterhours::EntityHelper::createPermanentEntity();
  input::add_singleton_components(entity,
                                  input::ProvidesInputMapping::GameMapping{});
  input::InputSystem system;
  auto frame = [&] {
    system.for_each_with(entity, entity.get<input::InputCollector>(),
                         entity.get<input::ProvidesMaxGamepadID>(),
                         entity.get<input::ProvidesInputMapping>(),
                         1.f / 60.f);
  };

  input::advance_mouse_button_frame(++test_frame);
  mouse_down[0] = true;
  frame();
  CHECK(input::is_mouse_button_pressed(0));
  CHECK(input::is_mouse_button_pressed(0));

  frame();
  CHECK(input::is_mouse_button_pressed(0));

  input::advance_mouse_button_frame(++test_frame);
  CHECK(!input::is_mouse_button_pressed(0));
  frame();
  CHECK(!input::is_mouse_button_pressed(0));
  CHECK(!input::is_mouse_button_pressed(0));

  // InputSystem gated for frames: the first reader samples, so a
  // button pressed meanwhile is reported as the press it is rather
  // than a silent false, and InputSystem resuming doesn't wipe it.
  mouse_down[1] = true;
  input::advance_mouse_button_frame(++test_frame);
  input::advance_mouse_button_frame(++test_frame);
  CHECK(input::is_mouse_button_pressed(1));
  CHECK(!input::is_mouse_button_pressed(0));
  frame();
  CHECK(input::is_mouse_button_pressed(1));
  CHECK(!input::is_mouse_button_pressed(0));

  // Mixed frame clocks: once SystemManager::run is the frame clock
  // and runs ahead of the explicit stamps, an update carrying a
  // stale explicit frame still samples (and expires) against the
  // effective frame instead of stamping a frame nobody reads.
  afterhours::SystemManager systems;
  for (int i = 0; i < 40; ++i) systems.run(1.f / 60.f);
  reset_edges();
  systems.run(1.f / 60.f);
  mouse_down[2] = true;
  input::update_mouse_button_edges(1);
  CHECK(input::is_mouse_button_pressed(2));
  input::update_mouse_button_edges(1);
  CHECK(input::is_mouse_button_pressed(2));
  systems.run(1.f / 60.f);
  CHECK(!input::is_mouse_button_pressed(2));
  input::update_mouse_button_edges();
  CHECK(!input::is_mouse_button_pressed(2));
  CHECK(input::is_mouse_button_down(2));

  // A real frame boundary owns the frame from here on. Readers before
  // InputSystem, a second SystemManager, the graphics API and a manual
  // tick_all loop all see one press, and it expires at the boundary.
  afterhours::graphics::end_drawing();
  mouse_down[2] = false;
  CHECK(!input::is_mouse_button_pressed(2));
  afterhours::graphics::end_drawing();
  mouse_down[2] = true;
  CHECK(input::is_mouse_button_pressed(2));
  afterhours::SystemManager second;
  second.run(1.f / 60.f);
  CHECK(input::is_mouse_button_pressed(2));
  CHECK(afterhours::graphics::is_mouse_button_pressed(2));
  frame();
  CHECK(input::is_mouse_button_pressed(2));
  afterhours::graphics::end_frame();
  CHECK(!input::is_mouse_button_pressed(2));
  CHECK(!afterhours::graphics::is_mouse_button_pressed(2));

  // No SystemManager at all: ticking systems by hand still works,
  // because end_frame is the boundary.
  afterhours::graphics::end_frame();
  mouse_down[2] = false;
  frame();
  CHECK(!input::is_mouse_button_pressed(2));
  afterhours::graphics::end_frame();
  mouse_down[2] = true;
  frame();
  CHECK(input::is_mouse_button_pressed(2));
  afterhours::graphics::end_frame();
  CHECK(!input::is_mouse_button_pressed(2));
#else
  // No backend: sampling always reads all-up, and expiry still
  // applies to the (empty) sample.
  input::update_mouse_button_edges(++test_frame);
  CHECK(!input::is_mouse_button_pressed(0));
  CHECK(!input::is_mouse_button_pressed(0));
  input::update_mouse_button_edges(test_frame);
  CHECK(!input::is_mouse_button_pressed(0));
  input::advance_mouse_button_frame(++test_frame);
  CHECK(!input::is_mouse_button_pressed(0));
#endif

  std::printf("\n%d/%d checks passed.\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    std::printf("SOME TESTS FAILED!\n");
    return 1;
  }
  std::printf("ALL TESTS PASSED.\n");
  return 0;
}
