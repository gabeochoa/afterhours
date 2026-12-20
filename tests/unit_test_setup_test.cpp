// Deliberately includes nothing else from afterhours. A game testing a
// pure header shouldn't pay for the UI, a backend, or Catch2 to say
// CHECK, and this file stops compiling the day that stops being true.
#include <afterhours/src/unit_test.h>

#include <cstdio>
#include <stdexcept>

using namespace afterhours::unit_test;

namespace {
int clamp_hunger(int value) {
  return value < 0 ? 0 : value > 100 ? 100 : value;
}

struct Quiet {
  std::FILE *out = std::fopen("/dev/null", "w");
  ~Quiet() {
    if (out) std::fclose(out);
  }
};
} // namespace

TEST(an_ordinary_test_reads_like_this) {
  CHECK(clamp_hunger(-4) == 0);
  CHECK(clamp_hunger(42) == 42);
  CHECK(clamp_hunger(900) == 100);
  CHECK_NEAR(0.1f + 0.2f, 0.3f, 0.001f);
}

TEST(a_failing_check_fails_the_run_without_stopping_it) {
  TestRegistry registry;
  registry.add("bad", [] { CHECK(1 == 2); });
  registry.add("after", [] { CHECK(true); });
  Quiet quiet;
  CHECK(registry.run("inner", {}, quiet.out) == 1);
  CHECK(registry.checks_run == 2 && registry.checks_passed == 1);
}

TEST(throwing_empty_and_unmatched_runs_dont_pass) {
  Quiet quiet;
  TestRegistry throwing;
  throwing.add("boom", [] { throw std::runtime_error("boom"); });
  CHECK(throwing.run("inner", {}, quiet.out) == 1);
  CHECK(throwing.checks_run == 1 && throwing.checks_passed == 0);

  TestRegistry empty;
  CHECK(empty.run("inner", {}, quiet.out) == 2);

  TestRegistry vacuous;
  vacuous.add("looks_fine", [] {});
  CHECK(vacuous.run("inner", {}, quiet.out) == 1);
  CHECK(vacuous.run("inner", "no_such_test", quiet.out) == 2);
}

TEST(the_filter_selects_by_substring) {
  Quiet quiet;
  TestRegistry registry;
  registry.add("hunger_clamps", [] { CHECK(true); });
  registry.add("thirst_clamps", [] { CHECK(false); });
  CHECK(registry.run("inner", "hunger", quiet.out) == 0);
  CHECK(registry.checks_run == 1);
}

AFTERHOURS_UNIT_TEST_MAIN("unit test setup")
