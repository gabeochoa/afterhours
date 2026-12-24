// key_queue_expiry_test.cpp
// Unread key FIFO entries die with their frame, so a long run costs the
// keys in flight rather than the keys it has ever pushed. The scale case
// is rockbottom's number, 381,000 keys, and it asserts queue sizes rather
// than wall clock so CI can't flake it; the milliseconds are printed for
// the reader. Timing note: on main a press matures one reset after it's
// injected, so an entry is visible in that next frame and expires at the
// reset ending it.

#include <afterhours/src/plugins/e2e_testing/test_input.h>

#include <chrono>
#include <cstdio>
#include <string>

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

int main() {
  std::printf("=== key queue expiry ===\n\n");
  test_input::detail::test_mode = true;

  // One frame at a time, with nobody popping.
  test_input::reset_all();
  inj::set_key_down(keys::A);
  inj::set_key_down(keys::B);
  std::printf("  injected A,B        queue %zu  pop would wait\n",
              inj::queued_key_presses());
  check(inj::pop_key_pressed() == 0, "entries aren't visible before their frame");
  test_input::reset_frame();
  std::printf("  their frame         queue %zu\n", inj::queued_key_presses());
  check(inj::queued_key_presses() == 2, "both entries live in their frame");
  test_input::reset_frame();
  std::printf("  frame after         queue %zu\n", inj::queued_key_presses());
  check(inj::queued_key_presses() == 0 && inj::pop_key_pressed() == 0,
        "unread entries expire instead of waiting for a later screen");

  // Order, partial drains, and new entries behind old ones.
  test_input::reset_all();
  inj::set_key_down(keys::A);
  inj::set_key_down(keys::B);
  inj::set_key_down(keys::C);
  test_input::reset_frame();
  check(inj::pop_key_pressed() == keys::A, "FIFO order holds");
  inj::set_key_down(keys::D); // D belongs to the next frame
  check(inj::pop_key_pressed() == keys::B,
        "this frame's entries keep popping in order");
  test_input::reset_frame();
  check(inj::queued_key_presses() == 1,
        "the unread C expired and only D remains");
  check(inj::pop_key_pressed() == keys::D, "D is readable in its own frame");
  check(inj::pop_key_pressed() == 0, "then nothing");

  // A held key is a level, not a queued edge.
  test_input::reset_all();
  inj::set_key_down(keys::SPACE);
  for (int i = 0; i < 300; ++i) test_input::reset_frame();
  check(inj::queued_key_presses() == 0, "its queue entry expired long ago");
  check(inj::is_key_down(keys::SPACE),
        "while the hold itself survived 300 resets");
  inj::set_key_up(keys::SPACE);
  test_input::reset_frame();
  test_input::reset_frame();
  check(!inj::is_key_down(keys::SPACE), "and it still releases normally");

  // Popping doesn't eat the action edge, and reading the edge doesn't
  // keep the queue alive. Both doors stay independent.
  test_input::reset_all();
  inj::set_key_down(keys::E);
  test_input::reset_frame();
  check(inj::consume_press(keys::E), "the action edge reads");
  check(inj::pop_key_pressed() == keys::E, "the FIFO entry was still there");

  // Rockbottom scale. The game reads action edges every frame and never
  // touches the FIFO, which is the shape that timed out after two hours.
  test_input::reset_all();
  constexpr int kFrames = 38100;
  constexpr int kPerFrame = 10;
  size_t largest_after_reset = 0;
  long long edges = 0;
  const auto start = std::chrono::steady_clock::now();
  for (int frame = 0; frame < kFrames; ++frame) {
    for (int i = 0; i < kPerFrame; ++i) inj::set_key_down(keys::A + i);
    test_input::reset_frame();
    largest_after_reset =
        std::max(largest_after_reset, inj::queued_key_presses());
    for (int i = 0; i < kPerFrame; ++i) edges += inj::consume_press(keys::A + i);
  }
  const double ms = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - start)
                        .count();
  std::printf("\n  %d keys over %d frames: queue peaked at %zu after a "
              "reset, %.1f ms\n",
              kFrames * kPerFrame, kFrames, largest_after_reset, ms);
  check(largest_after_reset == kPerFrame,
        "the queue never held more than one frame's keys");
  check(edges == static_cast<long long>(kFrames) * kPerFrame,
        "and every action edge still arrived");
  test_input::reset_frame();
  check(inj::queued_key_presses() == 0, "the run leaves nothing behind");

  // reset_all starts the frame count over with the queue.
  test_input::reset_all();
  inj::set_key_down(keys::A);
  test_input::reset_frame();
  check(inj::pop_key_pressed() == keys::A,
        "a fresh run's first key still matures on schedule");

  test_input::detail::test_mode = false;
  std::printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
