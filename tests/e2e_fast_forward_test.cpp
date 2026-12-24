#define AFTER_HOURS_USE_NONE 1
#include <afterhours/src/plugins/e2e_testing/fast_forward.h>
#include <afterhours/src/plugins/e2e_testing/harness.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours::testing;
static int run_count = 0, passed = 0;
static void check(bool c, const std::string &what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main() {
  {
    int steps = 0, renders = 0;
    double clock = 0;
    const auto r = run_fast_forward(
        {.max_steps = 60, .budget_ms = 12},
        {.update = [&] { ++steps; clock += 0.001; },
         .render = [&] { ++renders; },
         .finished = [&] { return steps >= 200; }},
        [&] { return clock; });
    check(r.steps == 12 && r.budget_spent, "the budget bounds the slice");
    check(renders == 1 && r.renders == 1, "and it renders once");
  }
  {
    int steps = 0;
    double clock = 0;
    const auto r = run_fast_forward(
        {.max_steps = 60, .budget_ms = 12},
        {.update = [&] { ++steps; clock += 1.0; },
         .finished = [] { return false; }},
        [&] { return clock; });
    check(r.steps == 1, "a step longer than the budget still runs once");
  }
  {
    int steps = 0, renders = 0;
    const auto r = run_fast_forward(
        {.max_steps = 60, .budget_ms = 0},
        {.update = [&] { ++steps; },
         .render = [&] { ++renders; },
         .finished = [&] { return steps >= 25; },
         .needs_render = [&] { return steps == 10; }},
        [] { return 0.0; });
    check(r.steps == 25 && r.finished, "stops at the end of the suite");
    check(renders == 2, "a render checkpoint mid-slice, plus the last frame");
  }
  {
    int steps = 0;
    const auto r = run_fast_forward({.max_steps = 1, .budget_ms = 12},
                                    {.update = [&] { ++steps; }},
                                    [] { return 0.0; });
    check(r.steps == 1 && steps == 1, "the default is the old behaviour");
    check(run_fast_forward({}, {}, [] { return 0.0; }).steps == 0,
          "no update, no steps, no crash");
  }
  {
    std::vector<char *> argv;
    std::vector<std::string> words = {"game", "--e2e", "--fast-forward"};
    for (auto &w : words) argv.push_back(w.data());
    check(parse_e2e_args(3, argv.data()).fast_forward_steps == 60,
          "bare --fast-forward is the browser default");
    words = {"game", "--fast-forward=240", "--fast-forward-budget-ms=8"};
    argv.clear();
    for (auto &w : words) argv.push_back(w.data());
    const auto args = parse_e2e_args(3, argv.data());
    check(args.fast_forward_steps == 240 && args.fast_forward_budget_ms == 8,
          "and both numbers are the caller's");
    words = {"game", "--e2e"};
    argv.clear();
    for (auto &w : words) argv.push_back(w.data());
    check(parse_e2e_args(2, argv.data()).fast_forward_steps == 1,
          "off unless asked");
  }
  std::printf("e2e_fast_forward_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}
