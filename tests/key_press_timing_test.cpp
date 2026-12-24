// key_press_timing_test.cpp
// An injected key press lands in the frame that injects it, the way a
// mouse press already did. The old one-frame delay was a delay in frames
// rather than time, so the same tap scheduled at 0.5s arrived at .533s
// in a 30fps run and .508s at 120fps; this test runs both and compares.
// It compiles against main and fails there.

#include <afterhours/src/plugins/e2e_testing/test_input.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;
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

// A game loop that wants a tap exactly at `at` seconds: it injects at the
// start of the frame that starts there, then samples like game code does.
struct Arrival {
  double press_time = -1;
  double release_time = -1;
  int press_frames = 0;
};
static Arrival run_at(double fps, double at) {
  test_input::reset_all();
  Arrival out;
  const double dt = 1.0 / fps;
  for (int frame = 0; frame < static_cast<int>(fps) * 2; ++frame) {
    const double time = frame * dt;
    test_input::reset_frame();
    if (std::fabs(time - at) < 1e-9) test_input::push_key(keys::SPACE);
    if (inj::consume_press(keys::SPACE)) {
      if (out.press_time < 0) out.press_time = time;
      ++out.press_frames;
    }
    if (inj::consume_release(keys::SPACE) && out.release_time < 0)
      out.release_time = time;
  }
  return out;
}

int main() {
  std::printf("=== key press timing ===\n\n");
  test_input::detail::test_mode = true;

  for (double target : {0.5, 1.0}) {
    const Arrival slow = run_at(30, target);
    const Arrival fast = run_at(120, target);
    std::printf("  tap at %.1fs   30fps press %.4f release %.4f   "
                "120fps press %.4f release %.4f\n",
                target, slow.press_time, slow.release_time, fast.press_time,
                fast.release_time);
    check(slow.press_time == target && fast.press_time == target,
          "the press arrives at the simulation time it was injected");
    check(slow.press_frames == 1 && fast.press_frames == 1,
          "exactly one frame carries it at either rate");
    check(slow.release_time > target && fast.release_time > target,
          "a tap's release still follows its press, never joins it");
  }

  // The injecting frame, reader by reader.
  test_input::reset_all();
  inj::set_key_down(keys::A);
  check(inj::consume_press(keys::A) && inj::consume_press(keys::A),
        "every reader in the injecting frame sees the press");
  check(inj::is_key_down(keys::A), "and the level in the same frame");
  check(inj::pop_key_pressed() == keys::A,
        "the FIFO doesn't wait a frame either");
  test_input::reset_frame();
  check(!inj::consume_press(keys::A) && inj::is_key_down(keys::A),
        "a read press ends at the reset while the hold continues");
  inj::set_key_up(keys::A);
  check(inj::consume_release(keys::A),
        "releasing a held key edges in the releasing frame");
  test_input::reset_frame();
  check(!inj::consume_release(keys::A), "and that edge is spent once read");

  // A tap injected whole: press now, release after the reset.
  test_input::reset_all();
  test_input::push_key(keys::B);
  std::printf("\n  tap          press %d release %d down %d\n",
              inj::consume_press(keys::B), inj::consume_release(keys::B),
              inj::peek_key_down(keys::B));
  check(!inj::consume_release(keys::B), "no release in the press frame");
  test_input::reset_frame();
  std::printf("  next frame   press %d release %d\n",
              inj::consume_press(keys::B), inj::consume_release(keys::B));
  check(inj::consume_release(keys::B), "the release has the next frame");
  test_input::reset_frame();
  check(!inj::consume_press(keys::B) && !inj::consume_release(keys::B),
        "then the tap is over");

  // Readers that run before the injecting command get the mouse's grace:
  // an unread edge survives exactly one reset.
  test_input::reset_all();
  inj::set_key_down(keys::C);
  test_input::reset_frame(); // nobody sampled anything
  check(inj::consume_press(keys::C),
        "an unread press is still there for the next frame's readers");
  test_input::reset_frame();
  check(!inj::consume_press(keys::C), "reading it ends the grace");

  test_input::reset_all();
  test_input::push_key(keys::D);
  test_input::reset_frame();
  check(inj::consume_press(keys::D) && inj::consume_release(keys::D),
        "an unread tap arrives whole next frame rather than vanishing");
  test_input::reset_frame();
  check(!inj::consume_press(keys::D) && !inj::consume_release(keys::D),
        "and it doesn't get a second grace");

  test_input::reset_all();
  inj::set_key_down(keys::E);
  test_input::reset_frame();
  test_input::reset_frame();
  check(!inj::consume_press(keys::E),
        "an unread press dies after its one grace frame");
  const auto unread = inj::take_unread_presses();
  check(unread.size() == 1, "and the injector still reports it unread");

  // Counts still mean counts: two presses are two press frames.
  test_input::reset_all();
  inj::set_key_down(keys::F);
  inj::set_key_down(keys::F);
  check(inj::consume_press(keys::F), "first of two presses");
  test_input::reset_frame();
  check(inj::consume_press(keys::F), "the second has the next frame");
  test_input::reset_frame();
  check(!inj::consume_press(keys::F), "and there isn't a third");

  // A release nobody read gets the same one reset.
  test_input::reset_all();
  inj::set_key_down(keys::G);
  check(inj::consume_press(keys::G), "held G");
  test_input::reset_frame();
  inj::set_key_up(keys::G);
  test_input::reset_frame();
  check(inj::consume_release(keys::G),
        "an unread release survives one reset");
  test_input::reset_frame();
  check(!inj::consume_release(keys::G), "then it's spent");

  // Pad buttons used the same delay and get the same contract.
  test_input::reset_all();
  inj::set_gamepad_available(0, true);
  inj::tap_gamepad_button(0, gamepad_buttons::RIGHT_FACE_DOWN);
  check(inj::consume_gamepad_press(0, gamepad_buttons::RIGHT_FACE_DOWN),
        "a pad button presses in its injecting frame");
  test_input::reset_frame();
  check(!inj::consume_gamepad_press(0, gamepad_buttons::RIGHT_FACE_DOWN) &&
            inj::is_gamepad_button_down(0, gamepad_buttons::RIGHT_FACE_DOWN),
        "the read edge ends while the tap is still down");
  test_input::reset_frame();
  check(!inj::is_gamepad_button_down(0, gamepad_buttons::RIGHT_FACE_DOWN),
        "and the tap lets go on schedule");
  inj::set_gamepad_button_down(0, gamepad_buttons::RIGHT_FACE_DOWN);
  test_input::reset_frame(); // unread
  check(inj::consume_gamepad_press(0, gamepad_buttons::RIGHT_FACE_DOWN),
        "an unread pad press survives one reset");

  test_input::detail::test_mode = false;
  std::printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
