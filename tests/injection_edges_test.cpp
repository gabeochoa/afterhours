// injection_edges_test.cpp
// Which frame each mouse edge is visible in, to which readers. The
// resurrection case is the exact sequence that fails on main: a right
// click, a reset, a left click, a reset, and the right press is back
// without anyone clicking it, because one press counter served every
// button.

#include <afterhours/src/plugins/e2e_testing/test_input.h>

#include <cstdio>
#include <string>

using namespace afterhours::testing;
namespace inj = input_injector;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

// A peek, so printing a frame can't spend the grace it's describing.
static void show(const char *label) {
  const auto &m = inj::detail::mouse;
  std::printf("  %-24s L(down,press,rel)=(%d,%d,%d) R=(%d,%d,%d) "
              "M=(%d,%d,%d)\n",
              label, m.left_down, m.just_pressed, m.just_released,
              m.right_down, m.right_just_pressed, m.right_just_released,
              m.middle_down, m.middle_just_pressed, m.middle_just_released);
}

static auto backend = [](int) { return false; };
static bool pressed(int b) { return test_input::is_mouse_button_pressed(b, backend); }
static bool down(int b) { return test_input::is_mouse_button_down(b, backend); }
static bool released(int b) { return test_input::is_mouse_button_released(b, backend); }
static void fresh() {
  test_input::detail::test_mode = true;
  test_input::reset_all();
}

int main() {
  std::printf("=== injection edges ===\n\n");

  // The bug, with only the clicked button read each frame.
  fresh();
  test_input::simulate_right_click(10, 10);
  check(pressed(1), "right click: press in its own frame");
  show("right click");
  test_input::reset_frame();
  show("reset 1");
  test_input::simulate_click(20, 20);
  check(pressed(0), "left click: its own press");
  show("left click");
  test_input::reset_frame();
  show("reset 2");
  check(!pressed(1), "no right press comes back without a right click");
  check(released(1) && !down(1),
        "the right click released on its own schedule instead");
  check(down(0) && !released(0), "while the left click is still in flight");
  test_input::reset_frame();
  show("reset 3");
  check(released(0) && !down(0) && !released(1),
        "the left release lands a frame later, alone");

  // Two seconds of held left button at 60Hz, read every frame, then an
  // ordinary click to prove nothing latched.
  fresh();
  int press_edges = 0, release_edges = 0, held_frames = 0;
  auto sample = [&] {
    press_edges += pressed(0);
    release_edges += released(0);
    held_frames += down(0);
  };
  test_input::set_mouse_position(5, 6);
  test_input::set_left_button_down(true);
  sample();
  for (int i = 0; i < 120; ++i) {
    test_input::reset_frame();
    sample();
  }
  std::printf("\n  two-second hold: %d held frames, %d press, %d release\n",
              held_frames, press_edges, release_edges);
  check(held_frames == 121 && press_edges == 1 && release_edges == 0,
        "one press, held across 120 resets, no release the test didn't ask for");
  test_input::set_left_button_down(false);
  check(released(0) && !down(0), "the release lands in the releasing frame");
  test_input::reset_frame();
  check(!released(0), "and it's spent after that frame");
  test_input::simulate_click(5, 6);
  check(pressed(0) && down(0), "a normal click still works afterwards");
  test_input::reset_frame();
  test_input::reset_frame();
  check(released(0), "and it releases by itself");

  // Buttons in flight together don't settle each other.
  fresh();
  test_input::set_left_button_down(true);
  check(pressed(0), "left held");
  test_input::reset_frame();
  test_input::simulate_right_click(1, 1);
  test_input::simulate_middle_click(1, 1);
  show("held L + R/M clicks");
  check(pressed(1) && pressed(2) && down(0),
        "right and middle press over a held left");
  test_input::reset_frame();
  show("reset");
  check(down(0) && down(1) && down(2) && !pressed(1) && !pressed(2),
        "their graces end without new edges");
  test_input::reset_frame();
  show("reset again");
  check(down(0) && released(1) && released(2),
        "the clicks let go and the hold doesn't");
  test_input::set_left_button_down(false);

  // The grace: a reader can run before the command that injects.
  fresh();
  test_input::set_left_button_down(true);
  test_input::reset_frame(); // nobody read it
  check(pressed(0) && pressed(0),
        "an unread hold survives one reset, for every reader that frame");
  test_input::reset_frame();
  check(!pressed(0) && down(0), "once read, the edge ends and the level stays");
  fresh();
  test_input::simulate_click(0, 0);
  test_input::reset_frame();
  test_input::reset_frame();
  check(!pressed(0), "an unread click doesn't survive a second reset");
  const auto unread = inj::take_unread_presses();
  check(unread.size() == 1 && unread[0] == "left mouse button",
        "and the injector still complains that nobody read it");

  // Edges need a transition.
  fresh();
  test_input::set_left_button_down(false);
  check(!released(0), "releasing an up button is no edge");
  test_input::set_left_button_down(true);
  check(pressed(0), "first press");
  test_input::reset_frame();
  test_input::simulate_mouse_press();
  check(!pressed(0), "clicking a held button doesn't invent a press");
  test_input::reset_frame();
  check(!pressed(0), "or resurrect one at the reset");

  // Wheel: stable for every reader, one unread reset, then gone.
  fresh();
  test_input::simulate_mouse_wheel(1.5f, -2.f);
  check(inj::consume_wheel().y == -2.f && inj::consume_wheel().y == -2.f,
        "every wheel reader in the frame sees the same turn");
  test_input::reset_frame();
  check(inj::consume_wheel().y == 0.f, "a read turn ends at the reset");
  test_input::simulate_mouse_wheel(0.f, 3.f);
  test_input::reset_frame();
  check(test_input::injected_mouse_state().wheel.y == 3.f,
        "an unread turn survives one reset");
  test_input::reset_frame();
  check(test_input::injected_mouse_state().wheel.y == 0.f,
        "peeking didn't consume it, and it dies at the next reset");
  test_input::simulate_mouse_wheel(0.f, 3.f);
  test_input::simulate_mouse_wheel(0.f, 0.f);
  check(inj::consume_wheel().y == 0.f, "setting zero clears an unread turn");

  // Readback: a driver doesn't track what it set, and looking doesn't
  // spend an edge.
  fresh();
  test_input::set_mouse_position(10, 20);
  test_input::set_mouse_position(17, 32);
  test_input::set_left_button_down(true);
  test_input::simulate_mouse_wheel(1.f, 2.f);
  const auto state = test_input::injected_mouse_state();
  std::printf("\n  readback pos (%.0f,%.0f) delta (%.0f,%.0f) wheel "
              "(%.0f,%.0f) left %d\n",
              state.position.x, state.position.y, state.delta.x,
              state.delta.y, state.wheel.x, state.wheel.y, state.left_down);
  check(state.position.x == 17 && state.position.y == 32 &&
            state.delta.x == 7 && state.delta.y == 12,
        "position and accumulated delta read back");
  check(state.left_down && !state.right_down && state.wheel.y == 2.f &&
            state.active,
        "so do buttons and the wheel");
  test_input::reset_frame();
  check(pressed(0),
        "the peek didn't mark the press read, so its grace still holds");

  test_input::detail::test_mode = false;
  std::printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
