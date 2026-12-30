#include "check.h"

#include <afterhours/src/gestures_macos.h>

#include <cstdio>
#include <string>

int main() {
  printf("Running gesture availability tests...\n\n");

  using afterhours::gestures::Availability;
  const auto first = afterhours::gestures::gesture_availability();
  const auto second = afterhours::gestures::gesture_availability();
  check(first == second, "the availability query is stable across calls");

#if defined(__APPLE__) && defined(AFTER_HOURS_ENABLE_MACOS_GESTURES)
  check(first == Availability::Unknown,
        "before install the answer is unknown, not a claim");
  afterhours::gestures::install_pinch_monitor();
  check(afterhours::gestures::gesture_availability() ==
            Availability::Available,
        "a live monitor means pinch can be delivered");
#else
  check(first == Availability::Unavailable,
        "a build with no gesture path reports unavailable");
  afterhours::gestures::install_pinch_monitor();
  check(afterhours::gestures::gesture_availability() ==
            Availability::Unavailable,
        "installing nothing stays unavailable");
#endif

  return report();
}
