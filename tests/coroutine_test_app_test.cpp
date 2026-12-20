#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_SOKOL) && \
    !defined(AFTER_HOURS_USE_NONE)
#define AFTER_HOURS_USE_NONE 1
#endif
#include <afterhours/src/plugins/e2e_testing/test_app.h>

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

using namespace afterhours;
using namespace afterhours::testing;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

struct OrderBook {
  std::string typed;
  int submits = 0;
  bool operator==(const OrderBook &) const = default;
};

static struct FakeGame {
  int frame = 0;
  OrderBook book;
  std::vector<std::pair<int, int>> chars;
  std::vector<std::pair<int, int>> presses;
  int clicks = 0;

  void reset() { *this = {}; }
  void tick() {
    ++frame;
    while (int cp = test_input::get_char_pressed([] { return 0; })) {
      chars.push_back({cp, frame});
      if (cp < 128)
        book.typed += static_cast<char>(cp);
    }
    for (int key : {keys::A, keys::B, keys::ENTER}) {
      if (!input_injector::consume_press(key))
        continue;
      presses.push_back({key, frame});
      if (key == keys::ENTER)
        ++book.submits;
    }
    if (input_injector::is_mouse_button_pressed())
      ++clicks;
  }
} game;

static TestApp submit_name(std::string name) {
  co_await type_text(std::move(name));
  co_await press_key(keys::ENTER);
}

TEST(generated_orders_keep_local_state) {
  OrderBook expected;
  for (int i = 0; i < 5; ++i) {
    const std::string name = std::format("item{}", i);
    expected.typed += name;
    ++expected.submits;
    co_await submit_name(name);
    expect(game.book == expected,
           "the press landed and local state still knows the whole book");
  }
  co_await wait_for_condition([] { return game.frame >= 10; }, 60,
                              "ten frames");
  expect_eq(game.book.submits, 5, "submits");
}

TEST(never_finishes) {
  while (true)
    co_await wait_for_frames(1);
}

static void run(CoroutineTestRunner &runner, int max_ticks = 500) {
  for (int i = 0; i < max_ticks && !runner.complete; ++i) {
    runner.tick();
    game.tick();
  }
}

static TestAppArgs parse(std::vector<std::string> words) {
  std::vector<char *> argv{const_cast<char *>("app")};
  for (auto &w : words)
    argv.push_back(w.data());
  return parse_test_app_args(static_cast<int>(argv.size()), argv.data());
}

int main() {
  {
    game.reset();
    SystemManager systems;
    PluginContext(systems).use(
        CoroutineTestsPlugin{.run_test = "generated_orders_keep_local_state",
                             .frame_budget = 200});
    systems.register_update_system([](float) { game.tick(); });
    auto *state = EntityHelper::get_singleton_cmp<CoroutineTestState>();
    check(state != nullptr, "plugin installs its runner singleton");
    for (int i = 0; state && i < 200 && !state->runner.complete; ++i)
      systems.tick(EntityHelper::get_entities_for_mod(), 1.f / 60.f);
    check(state && state->runner.passed(),
          "plugin runs a registered coroutine: " +
              (state ? state->runner.error : std::string("no state")));
    check(game.book == OrderBook{"item0item1item2item3item4", 5},
          "the game saw every typed name and submit");
    bool one_per_frame = !game.chars.empty();
    for (size_t i = 1; i < game.chars.size(); ++i)
      one_per_frame &= game.chars[i].second > game.chars[i - 1].second;
    check(one_per_frame, "default pacing delivers one character per frame");
    EntityHelper::delete_all_entities(true);
  }

  {
    game.reset();
    CoroutineTestRunner runner;
    runner.pacing = InputPacing::Immediate;
    runner.start("immediate", []() -> TestApp {
      co_await type_text("abcd");
      expect_eq(static_cast<int>(game.book.typed.size()), 4, "typed");
      co_await press_keys({keys::A, keys::B});
    }());
    run(runner);
    check(runner.passed(), "immediate pacing passes: " + runner.error);
    check(game.chars.size() == 4 &&
              game.chars.front().second == game.chars.back().second,
          "immediate typing lands in one frame");
    check(game.presses.size() == 2 &&
              game.presses[0].second == game.presses[1].second,
          "immediate keys land in one frame");
  }

  {
    game.reset();
    CoroutineTestRunner runner;
    runner.start("paced_keys", []() -> TestApp {
      co_await press_keys({keys::A, keys::B});
      expect_eq(static_cast<int>(game.presses.size()), 2, "presses");
      const int before = co_await test_frame();
      co_await wait_for_frames(5);
      expect_eq(co_await test_frame(), before + 5, "wait_for_frames");
      co_await click(10.f, 20.f);
    }());
    run(runner);
    check(runner.passed(), "paced keys, exact wait, click: " + runner.error);
    check(game.presses.size() == 2 &&
              game.presses[1].second > game.presses[0].second,
          "default pacing keeps keys off the same frame");
    check(game.clicks == 1, "one click is seen once");
  }

  {
    game.reset();
    CoroutineTestRunner runner;
    runner.frame_budget = 10;
    check(runner.start("never_finishes"), "registry starts by name");
    run(runner, 100);
    check(runner.complete && !runner.passed() && runner.frame == 10,
          "frame budget stops a test that never finishes");
    check(runner.error.find("never_finishes") != std::string::npos &&
              runner.error.find("frame budget of 10") != std::string::npos,
          "timeout names the test and budget: " + runner.error);
    check(!test_input::detail::test_mode, "timeout clears test mode");
  }

  for (int budget : {5, 6}) {
    game.reset();
    CoroutineTestRunner runner;
    runner.frame_budget = budget;
    runner.start("edge", []() -> TestApp { co_await wait_for_frames(5); }());
    run(runner, 100);
    check(runner.passed() == (budget == 6),
          std::format("finishing on the budget frame passes, one later "
                      "fails (budget {})",
                      budget));
  }

  {
    game.reset();
    CoroutineTestRunner runner;
    runner.start("condition_timeout", []() -> TestApp {
      co_await wait_for_condition([] { return false; }, 5, "the widget");
    }());
    run(runner);
    check(!runner.passed() &&
              runner.error.find("the widget not met within 5 frames") !=
                  std::string::npos,
          "condition timeout says what never happened: " + runner.error);
  }

  {
    game.reset();
    CoroutineTestRunner runner;
    runner.start("assertion", []() -> TestApp {
      co_await wait_for_frames(1);
      expect_eq(3, 4, "submits");
    }());
    run(runner);
    check(!runner.passed() &&
              runner.error.find("submits: expected 4, got 3") !=
                  std::string::npos,
          "a failed expect_eq fails the test with both values");
  }

  {
    CoroutineTestRunner runner;
    check(!runner.start("no_such_test") && runner.complete &&
              runner.error.find("no_such_test") != std::string::npos &&
              runner.error.find("never_finishes") != std::string::npos,
          "unknown run name fails and lists what exists");
  }

  {
    game.reset();
    CoroutineTestRunner runner;
    runner.start("utf8", []() -> TestApp { co_await type_text("caf\xc3\xa9"); }());
    run(runner);
    check(runner.passed() && game.chars.size() == 4 &&
              game.chars.back().first == 0xE9,
          "typing sends codepoints, not bytes");
    CoroutineTestRunner bad;
    bad.start("bad_utf8",
              []() -> TestApp { co_await type_text("caf\xc3"); }());
    run(bad);
    check(!bad.passed() &&
              bad.error.find("not valid UTF-8") != std::string::npos,
          "invalid UTF-8 fails instead of typing replacement bytes");
  }

  {
    test_input::reset_all();
    check(test_input::push_text("ab") && !test_input::push_text("\xc3") &&
              test_input::detail::key_queue.size() == 2,
          "push_text still queues valid text and refuses bad UTF-8 whole");
    test_input::reset_all();
  }

  {
    const std::string list = test_list_text();
    check(list.find("generated_orders_keep_local_state") != std::string::npos &&
              list.find("never_finishes") != std::string::npos,
          "list names every registered test");
    check(parse({"--list-tests"}).list_tests, "--list-tests");
    const auto run_args = parse({"--run-test", "never_finishes",
                                 "--test-frame-budget=42", "--headless"});
    check(run_args.run_test == "never_finishes" &&
              run_args.frame_budget == 42 && run_args.error.empty() &&
              run_args.consumed_flags.count("--run-test") &&
              !run_args.consumed_flags.count("--headless"),
          "--run-test separated, budget with =, other flags left alone");
    check(parse({"--run-test=never_finishes"}).run_test == "never_finishes",
          "--run-test=name");
    check(!parse({"--run-test"}).error.empty(),
          "--run-test without a name is an error, not an empty run");
    check(!parse({"--test-frame-budget", "many"}).error.empty() &&
              !parse({"--test-frame-budget", "0"}).error.empty(),
          "bad frame budget is an error");
    check(parse({"--", "--list-tests"}).list_tests == false,
          "-- ends flag parsing");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
