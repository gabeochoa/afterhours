# Unit tests

`src/unit_test.h` provides cases, checks, filtering, and an exit code without including afterhours or Catch2.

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

```sh
clang++ -std=c++20 -Wall -Wextra -Ivendor tests/hunger_test.cpp -o output/hunger_test
./output/hunger_test            # everything
./output/hunger_test --list
./output/hunger_test clamps     # substring filter
```

Failed checks continue; throws fail their case. No registered or matching tests exits 2, and no checks exits 1.

`CHECK_NEAR(a, b, eps)` takes an explicit epsilon. `CHECK_APPROX` is the UI tests' 1.5-pixel layout tolerance.

There are no fixtures or process isolation: use a struct and one binary per file. Catch2 remains for benchmarks and matchers. Predefined `TEST`/`CHECK` macros step aside. `tests/ui_test_harness.h` re-exports this registry.
