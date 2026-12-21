// Pending input, sampled without consuming it: the injector a script drives,
// and the raylib latch a poll leaves behind.

#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/input_system.h>

#include <cstdio>
#include <string>

using namespace afterhours;
namespace inj = testing::input_injector;
using Bits = input_activity::Bits;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main() {
  printf("Running pending_input_activity tests...\n\n");
  testing::test_input::detail::test_mode = true;
  testing::test_input::reset_all();
  window_events::clear();

  auto idle = input::pending_activity();
  check(!idle.any() && !idle.held && !idle.wants_frame(),
        "nothing injected, nothing pending");

  // Text first, because it is the queue that could not be looked at.
  testing::test_input::push_text("hi");
  auto text = input::pending_activity();
  check(text.contains(Bits::Text), "characters waiting say so");
  check(input::pending_activity().bits == text.bits,
        "sampling twice gives the same answer");
  check(input::get_char_pressed() == 'h' && input::get_char_pressed() == 'i',
        "and the field still reads both characters, in order");
  check(!input::pending_activity().contains(Bits::Text),
        "a drained queue stops reporting itself");

  const auto before = input::pending_activity().generation;
  testing::test_input::push_key(keys::A);
  auto key = input::pending_activity();
  check(key.contains(Bits::Key) && key.generation > before,
        "a key press is pending and the generation moved");
  testing::test_input::push_key(keys::B);
  check(input::pending_activity().generation > key.generation,
        "a second press moves it again, though the bit was already set");
  testing::test_input::reset_all();

  inj::set_key_held(keys::LEFT_SUPER);
  auto held = input::pending_activity();
  check(held.held && !held.any() && held.wants_frame(),
        "a held modifier is held, not an edge");
  inj::reset_all();

  testing::test_input::simulate_click(40.f, 40.f);
  check(input::pending_activity().contains(Bits::Pointer),
        "an injected click is pointer activity");
  testing::test_input::reset_all();
  inj::set_mouse_wheel(0.f, -2.f);
  auto wheel = input::pending_activity();
  check(wheel.contains(Bits::Wheel) && input::get_mouse_wheel_move() == -2.f,
        "the wheel delta is still whole after being sampled");
  testing::test_input::reset_all();

  window_events::push({window_events::Type::Resized, 800, 600, 2.f});
  check(input::pending_activity().contains(Bits::Window) &&
            window_events::pending_count() == 1,
        "a window event is pending and still in the queue");
  check(window_events::take().size() == 1 &&
            !input::pending_activity().contains(Bits::Window),
        "taking it is what clears the bit");

  // The raylib latch, as a poll leaves it. No window in this process, so the
  // state is set the way capture_host_input sets it; what is under test is
  // that the reduction reads it without taking anything.
  auto &state = graphics::raylib_backend::host_input_state();
  state = {};
  state.chars = {'x', 'y'};
  state.keys = {keys::A};
  state.key_pressed[keys::A] = true;
  state.key_edge = true;
  state.button_pressed[0] = true;
  state.button_edge = true;
  state.wheel_y = 3.f;
  state.window_resized = true;
  auto latched = graphics::raylib_backend::pending_input_activity();
  check(latched.contains(Bits::Pointer) && latched.contains(Bits::Key) &&
            latched.contains(Bits::Text) && latched.contains(Bits::Wheel) &&
            latched.contains(Bits::Window),
        "every latched class reports");
  check(state.chars.size() == 2 && state.keys.size() == 1 &&
            state.wheel_y == 3.f,
        "and none of it was consumed to find out");
  check(graphics::RaylibPlatformAPI::is_key_pressed(keys::A),
        "a deferred frame can still find which key it was");
  graphics::raylib_backend::clear_frame_input();
  auto cleared = graphics::raylib_backend::pending_input_activity();
  check(!cleared.any(), "a frame boundary withdraws the lot");

  testing::test_input::reset_all();
  testing::test_input::detail::test_mode = false;
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
