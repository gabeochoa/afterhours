#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/harness.h>

#include <chrono>
#include <fstream>

using namespace afterhours;
using namespace afterhours::testing;

struct ScriptDir {
  std::filesystem::path directory = std::filesystem::temp_directory_path() /
      ("afterhours-exit-" + std::to_string(
          std::chrono::steady_clock::now().time_since_epoch().count()));
  ScriptDir() { std::filesystem::create_directory(directory); }
  ~ScriptDir() { std::filesystem::remove_all(directory); }
  std::string add(const std::string &name, const std::string &text) {
    auto path = directory / (name + ".e2e");
    std::ofstream(path) << text;
    return path.string();
  }
};
static void run(E2ERunner &runner) {
  auto &coll = EntityHelper::get_default_collection();
  E2ECommandCleanupSystem cleanup;
  for (int frame = 0; frame < 300 && !runner.is_finished(); ++frame) {
    runner.tick(0.1f);
    coll.merge_entity_arrays();
    for (auto &e : coll.get_entities()) {
      if (!e || !e->has<PendingE2ECommand>()) continue;
      auto &command = e->get<PendingE2ECommand>();
      if (command.is("ok")) command.consume();
      if (command.is("broken")) command.fail("broken \"on\" purpose");
      cleanup.for_each_with(*e, command, 0.f);
    }
    coll.cleanup();
  }
}

TEST(running_then_passed) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  E2ERunner runner;
  runner.load_script(dir.add("passes", "ok\nok\n"));
  CHECK(e2e_exit_status().status == "running");
  run(runner);
  CHECK(e2e_exit_status().status == "passed");
  CHECK(e2e_exit_status().passed == 1 && e2e_exit_status().failed == 0);
  CHECK(e2e_exit_status().errors.empty());
  CHECK(e2e_exit_status_json(e2e_exit_status()) ==
        R"({"status":"passed","passed":1,"failed":0,"errors":[]})");
}

TEST(a_failure_names_the_script) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  E2ERunner runner;
  runner.load_script(dir.add("breaks", "broken\n"));
  run(runner);
  CHECK(e2e_exit_status().status == "failed");
  CHECK(e2e_exit_status().failed == 1);
  CHECK(e2e_exit_status().errors.size() == 1);
  CHECK(e2e_exit_status().errors[0].find("breaks") == 0);
}

TEST(an_empty_script_fails_at_load_not_in_silence) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  E2ERunner runner;
  runner.load_script(dir.add("empty", "# nothing\n"));
  CHECK(e2e_exit_status().status == "failed");
}

TEST(json_escapes_what_a_script_can_contain) {
  E2EExitStatus state{"failed", 0, 1, {"a \"quoted\" \\ name\nline"}};
  const std::string json = e2e_exit_status_json(state);
  CHECK(json.find(R"(\"quoted\")") != std::string::npos);
  CHECK(json.find("\\u000a") != std::string::npos);
  CHECK(json.find('\n') == std::string::npos);
}

int main() { return ui_test::run_registered_tests("e2e_web_exit_test"); }
