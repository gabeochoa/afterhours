// press_delay_test.cpp
// This file used to pin the delay it was named for: an injected press
// wasn't readable until the next frame, undocumented and load-bearing,
// and cartographer lost time to it twice. The press now lands in its
// injecting frame, so the test pins the contract that replaced it. The
// frame-rate comparison lives in key_press_timing_test.

#include <afterhours/src/plugins/e2e_testing/input_injector.h>

#include <cstdio>
#include <string>

namespace inj = afterhours::testing::input_injector;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static constexpr int kKey = 65; // 'A'

int main() {
  printf("=== synthetic press timing ===\n\n");
  inj::reset_all();

  {
    inj::set_key_down(kKey);
    const bool same_frame = inj::consume_press(kKey);
    printf("  same frame as key_down: %s\n", same_frame ? "seen" : "not seen");
    check(same_frame, "a press is readable on the frame it was injected");
  }

  // Action mappings sharing a key all have to see it.
  check(inj::consume_press(kKey),
        "two readers in one frame both see the same press");

  {
    inj::reset_frame();
    const bool next = inj::consume_press(kKey);
    printf("  one frame later:        %s\n", next ? "seen" : "not seen");
    check(!next, "a read press is spent after its frame");
  }

  // A reader before the injecting command still gets its one grace.
  inj::reset_all();
  inj::set_key_down(kKey);
  inj::reset_frame();
  check(inj::consume_press(kKey), "an unread press survives one reset");
  inj::reset_frame();
  check(!inj::consume_press(kKey), "and no more than one");

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
