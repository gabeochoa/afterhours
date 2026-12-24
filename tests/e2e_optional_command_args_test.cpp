// Optional and defaulted typed arguments, plus the retry on_args used
// to eat. The commands are toss's own shapes: `spawn_ball [left|right]`
// and `expect_hand_at left x y [tolerance]` stayed hand-parsed because
// typed registration could only spell fixed arity.
#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/command_registry.h>
#include <afterhours/src/plugins/e2e_testing/runner.h>

#include <chrono>
#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::testing;

struct CommandFixture {
  EntityCollection collection;
  SystemManager systems;

  CommandFixture() { EntityHelper::set_default_collection(&collection); }
  ~CommandFixture() { EntityHelper::set_default_collection(nullptr); }

  PendingE2ECommand &run(std::string name, std::vector<std::string> args) {
    Entity &entity = collection.createEntity();
    auto &cmd = entity.addComponent<PendingE2ECommand>();
    cmd.name = std::move(name);
    cmd.args = std::move(args);
    collection.merge_entity_arrays();
    systems.run(1.f / 60.f);
    return cmd;
  }
};

// Dec 19 spared a running command from on_args' free consume, but not a
// retrying one, so an assertion that needed a few frames became a silent
// pass on its first. This one only passes on its fourth evaluation.
TEST(on_args_lets_an_assertion_fail_first_and_pass_later) {
  CommandFixture f;
  auto registry = std::make_unique<CommandRegistry>();
  int value = 0, calls = 0;
  bool passed = false;
  registry->on_args("expect_value", 1, "expect_value N",
                    [&](PendingE2ECommand &cmd) {
                      calls++;
                      const int want = cmd.arg_as<int>(0);
                      if (value < want) {
                        cmd.retry_with(std::format("value is {}", value));
                        return;
                      }
                      passed = true;
                      cmd.consume();
                    });
  f.systems.register_update_system(std::move(registry));
  register_cleanup(f.systems);
  f.systems.register_update_system([&](float) { value++; });

  const auto path = std::filesystem::temp_directory_path() /
                    ("ah-optional-args-" +
                     std::to_string(std::chrono::steady_clock::now()
                                        .time_since_epoch()
                                        .count()) +
                     ".e2e");
  std::ofstream(path) << "expect_value 3\n";
  E2ERunner runner;
  runner.load_script(path.string());
  for (int i = 0; i < 120 && !runner.is_finished(); i++) {
    runner.tick(1.f / 60.f);
    f.systems.run(1.f / 60.f);
  }
  std::printf("  retrying assertion: calls=%d value=%d passed=%d\n", calls,
              value, passed ? 1 : 0);
  CHECK(runner.is_finished());
  CHECK(calls == 4);
  CHECK(passed && value >= 3);
  CHECK(!runner.has_failed());
  std::filesystem::remove(path);
}

TEST(optional_arguments_may_be_left_off_the_line) {
  CommandFixture f;
  std::vector<std::optional<std::string>> sides;
  register_command<std::optional<std::string>>(
      f.systems, "spawn_ball",
      [&](PendingE2ECommand &cmd, std::optional<std::string> side) {
        sides.push_back(side);
        cmd.consume();
      });
  CHECK(f.run("spawn_ball", {}).succeeded());
  CHECK(f.run("spawn_ball", {"left"}).succeeded());
  CHECK(sides.size() == 2 && !sides[0] && sides[1] == "left");
  auto &many = f.run("spawn_ball", {"left", "right"});
  CHECK(!many.succeeded());
  CHECK(many.error_message == "spawn_ball takes 0 to 1 arguments, got 2");
  CHECK(sides.size() == 2); // wrong arity never calls the handler
}

TEST(tolerance_trailers_and_bad_present_arguments) {
  CommandFixture f;
  std::vector<std::optional<float>> tolerances;
  register_command<std::string, float, float, std::optional<float>>(
      f.systems, "expect_hand_at",
      [&](PendingE2ECommand &cmd, std::string, float, float,
          std::optional<float> tol) {
        tolerances.push_back(tol);
        cmd.consume();
      });
  CHECK(f.run("expect_hand_at", {"left", "1", "2"}).succeeded());
  CHECK(f.run("expect_hand_at", {"left", "1", "2", "0.25"}).succeeded());
  CHECK(tolerances.size() == 2 && !tolerances[0] && tolerances[1] == 0.25f);
  auto &few = f.run("expect_hand_at", {"left", "1"});
  CHECK(few.error_message == "expect_hand_at takes 3 to 4 arguments, got 2");
  auto &bad = f.run("expect_hand_at", {"left", "1", "2", "wide"});
  CHECK(!bad.succeeded());
  CHECK(bad.error_message ==
        "expect_hand_at: cannot parse argument 4 'wide'");
  CHECK(tolerances.size() == 2); // a bad optional is not an absent one
}

TEST(defaults_fill_the_trailing_arguments) {
  CommandFixture f;
  std::vector<std::tuple<std::string, int, float>> seen;
  register_command<std::string, int, float>(
      f.systems, "spawn", command_defaults(2, 0.5f),
      [&](PendingE2ECommand &cmd, std::string side, int count, float tol) {
        seen.emplace_back(side, count, tol);
        cmd.consume();
      });
  CHECK(f.run("spawn", {"left"}).succeeded());
  CHECK(f.run("spawn", {"left", "5"}).succeeded());
  CHECK(f.run("spawn", {"right", "5", "1.5"}).succeeded());
  CHECK(seen.size() == 3);
  CHECK((seen[0] == std::tuple<std::string, int, float>{"left", 2, 0.5f}));
  CHECK((seen[1] == std::tuple<std::string, int, float>{"left", 5, 0.5f}));
  CHECK((seen[2] == std::tuple<std::string, int, float>{"right", 5, 1.5f}));
  auto &many = f.run("spawn", {"a", "1", "2", "3"});
  CHECK(many.error_message == "spawn takes 1 to 3 arguments, got 4");

  // A string default given as a literal arrives as the argument type.
  CommandFixture g;
  std::string label;
  register_command<int, std::string>(
      g.systems, "note", command_defaults("boot"),
      [&](PendingE2ECommand &cmd, int, std::string text) {
        label = text;
        cmd.consume();
      });
  CHECK(g.run("note", {"1"}).succeeded() && label == "boot");
  CHECK(g.run("note", {"1", "play"}).succeeded() && label == "play");
}

TEST(fixed_arity_messages_did_not_move) {
  CommandFixture f;
  register_command<int, int>(f.systems, "set_score",
                             [](PendingE2ECommand &, int, int) {});
  CHECK(f.run("set_score", {"3"}).error_message ==
        "set_score takes 2 arguments, got 1");
}

TEST(optional_and_defaulted_commands_work_from_a_script) {
  CommandFixture f;
  std::vector<std::string> log;
  register_command<std::optional<std::string>>(
      f.systems, "spawn_ball",
      [&](PendingE2ECommand &cmd, std::optional<std::string> side) {
        log.push_back(side.value_or("either"));
        cmd.consume();
      });
  register_command<std::string, float>(
      f.systems, "expect_hand", command_defaults(0.5f),
      [&](PendingE2ECommand &cmd, std::string side, float tol) {
        log.push_back(std::format("{}@{:.2f}", side, tol));
        cmd.consume();
      });
  register_unknown_handler(f.systems);
  register_cleanup(f.systems);
  const auto path = std::filesystem::temp_directory_path() /
                    ("ah-optional-script-" +
                     std::to_string(std::chrono::steady_clock::now()
                                        .time_since_epoch()
                                        .count()) +
                     ".e2e");
  std::ofstream(path) << "spawn_ball\n"
                         "spawn_ball right\n"
                         "expect_hand left\n"
                         "expect_hand right 1.25\n";
  E2ERunner runner;
  runner.load_script(path.string());
  for (int i = 0; i < 120 && !runner.is_finished(); i++) {
    runner.tick(1.f / 60.f);
    f.systems.run(1.f / 60.f);
  }
  CHECK(runner.is_finished() && !runner.has_failed());
  CHECK((log == std::vector<std::string>{"either", "right", "left@0.50", "right@1.25"}));
  std::filesystem::remove(path);
}

// A retrying typed assertion keeps its parsed optional across frames.
TEST(typed_retry_reparses_and_passes_later) {
  CommandFixture f;
  int value = 0, calls = 0;
  register_command<int, std::optional<int>>(
      f.systems, "expect_least",
      [&](PendingE2ECommand &cmd, int want, std::optional<int> slack) {
        calls++;
        cmd.expect(value + slack.value_or(0) >= want,
                   std::format("value is {}", value));
      });
  register_cleanup(f.systems);
  f.systems.register_update_system([&](float) { value++; });
  auto &cmd = f.run("expect_least", {"3"});
  for (int i = 0; i < 10 && !cmd.is_consumed(); i++)
    f.systems.run(1.f / 60.f);
  CHECK(cmd.is_consumed() && cmd.succeeded());
  CHECK(calls == 4);
}

int main() {
  return ui_test::run_registered_tests("E2E optional command args");
}
