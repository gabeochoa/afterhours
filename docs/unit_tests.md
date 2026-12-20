# Unit tests without a framework decision

Most game tests need cases, checks, and an exit code. They don't need
matchers, sections, or nineteen thousand lines of Catch2 in every
translation unit, which is why so many files define their own `CHECK`
and hand-write `main` instead. `src/unit_test.h` is that small framework
once, and it includes nothing from afterhours, so testing a pure header
doesn't drag in the UI or a backend.

```cpp
#include <afterhours/src/unit_test.h>
#include "../src/hunger.h"

TEST(hunger_clamps_at_both_ends) {
  CHECK(clamp_hunger(-4) == 0);
  CHECK(clamp_hunger(900) == 100);
  CHECK_NEAR(decay(100.f, 0.5f), 70.7f, 0.1f);
}

AFTERHOURS_UNIT_TEST_MAIN("hunger")
```

That's the whole setup. Compile the file the way the game already
compiles a test, with afterhours on the include path, and link only what
the code under test needs — often nothing:

```sh
clang++ -std=c++20 -Wall -Wextra -Ivendor tests/hunger_test.cpp -o output/hunger_test
./output/hunger_test            # everything
./output/hunger_test --list
./output/hunger_test clamps     # substring filter
```

A failed check prints the expression and the run keeps going, so one red
case doesn't hide the rest. A throwing test counts as a failure rather
than taking the binary down. Nothing passes vacuously: no registered
tests or a filter that matches none exits 2, and a run whose tests made
no checks exits 1.

`CHECK_NEAR(a, b, eps)` says its epsilon out loud. `CHECK_APPROX` keeps
the 1.5-pixel layout tolerance this repo's UI tests have always used, so
don't reach for it in simulation code by accident.

Two things this deliberately isn't. There's no fixture or setup/teardown
machinery, because a struct with a constructor already is one, and no
process isolation, because one binary per test file already gives you
that. Catch2 stays vendored for the benchmarks and the rare test that
wants matchers. Games with their own `CHECK` don't have to migrate
anything to use this in a new file; the macros here step aside when a
file already defined its own.

This repo's UI harness is the first consumer rather than a second copy:
`tests/ui_test_harness.h` re-exports this registry, so its tests keep
their spelling while the framework itself no longer lives behind the
renderer.
