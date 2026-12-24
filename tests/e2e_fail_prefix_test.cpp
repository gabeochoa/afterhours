// `fail_` means the script is expected to fail, however it was loaded.
// Batch mode always knew that; a single script didn't, so a parallel
// runner with one process per script reported expected failures as real
// ones and, worse, an expected failure that started passing as green.
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/harness.h>

#include <chrono>
#include <fstream>

using namespace afterhours;
using namespace afterhours::testing;

struct ScriptDir {
  std::filesystem::path directory = std::filesystem::temp_directory_path() /
      ("afterhours-fail-prefix-" + std::to_string(
          std::chrono::steady_clock::now().time_since_epoch().count()));
  ScriptDir() { std::filesystem::create_directory(directory); }
  ~ScriptDir() { std::filesystem::remove_all(directory); }
  std::string add(const std::string &name, const std::string &text) {
    auto path = directory / (name + ".e2e");
    std::ofstream(path) << text;
    return path.string();
  }
  std::string read(const std::string &name) {
    std::ifstream in(directory / name);
    return {std::istreambuf_iterator<char>(in), {}};
  }
};

static void run(E2ERunner &runner) {
  auto &coll = EntityHelper::get_default_collection();
  E2ECommandCleanupSystem cleanup;
  for (int frame = 0; frame < 400 && !runner.is_finished(); ++frame) {
    runner.tick(0.1f);
    coll.merge_entity_arrays();
    for (auto &e : coll.get_entities()) {
      if (!e || !e->has<PendingE2ECommand>()) continue;
      auto &command = e->get<PendingE2ECommand>();
      if (command.is("ok")) command.consume();
      if (command.is("broken")) command.fail("broken on purpose");
      cleanup.for_each_with(*e, command, 0.f);
    }
    coll.cleanup();
  }
}

struct Captured {
  static inline std::string text;
  decltype(log_sink_fn) previous = log_sink_fn;
  Captured() {
    text.clear();
    log_sink_fn = [](const char *, const char *message) {
      text += message;
      text += '\n';
    };
  }
  ~Captured() { log_sink_fn = previous; }
};

TEST(single_expected_failure_that_fails_passes) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  E2ERunner runner;
  runner.load_script(dir.add("fail_broken", "ok\nbroken\n"));
  run(runner);
  CHECK(runner.is_finished());
  CHECK(!runner.has_failed());
  const auto results = runner.results();
  CHECK(results.size() == 1 && results[0].passed &&
        !results[0].expected_to_pass && results[0].error_count == 1);
  runner.set_results_path((dir.directory / "out.json").string());
  Captured log;
  runner.print_results();
  CHECK(log.text.find("[PASS] fail_broken (expected failure, 1 error)") !=
        std::string::npos);
  const std::string json = dir.read("out.json");
  CHECK(json.find("\"expected_to_pass\": false") != std::string::npos);
  CHECK(json.find("\"success\": true") != std::string::npos);
}

TEST(single_expected_failure_that_passes_fails_the_run) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  E2ERunner runner;
  runner.load_script(dir.add("fail_fixed", "ok\nok\n"));
  run(runner);
  CHECK(runner.is_finished());
  CHECK(runner.has_failed());
  const auto results = runner.results();
  CHECK(results.size() == 1 && !results[0].passed &&
        !results[0].expected_to_pass && results[0].error_count == 0);
  Captured log;
  runner.print_results();
  std::printf("  summary: %s", log.text.c_str());
  CHECK(log.text.find(
            "[FAIL] fail_fixed: expected to fail, but it passed") !=
        std::string::npos);
  CHECK(runner.write_results_json((dir.directory / "out.json").string()));
  const std::string json = dir.read("out.json");
  CHECK(json.find("\"passed\": 0,") != std::string::npos);
  CHECK(json.find("\"success\": false") != std::string::npos);
}

TEST(directory_summary_names_the_expected_failure_that_passed) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  dir.add("a_good", "ok\n");
  dir.add("fail_broken", "broken\n");
  dir.add("fail_fixed", "ok\n");
  E2ERunner runner;
  runner.load_scripts_from_directory(dir.directory.string());
  run(runner);
  CHECK(runner.has_failed());
  const auto results = runner.results();
  CHECK(results.size() == 3);
  CHECK(results[0].passed && results[1].passed && !results[2].passed);
  Captured log;
  runner.print_results();
  CHECK(log.text.find("Scripts passed: 2") != std::string::npos);
  CHECK(log.text.find("fail_fixed: expected to fail, but it passed") !=
        std::string::npos);
}

TEST(load_errors_are_not_expected_failures) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  E2ERunner missing;
  missing.load_script((dir.directory / "fail_nope.e2e").string());
  CHECK(missing.is_finished() && missing.has_failed());
  E2ERunner empty;
  empty.load_script(dir.add("fail_empty", "# nothing here\n"));
  CHECK(empty.is_finished() && empty.has_failed());
  CHECK(empty.results().size() == 1 && !empty.results()[0].passed);
}

TEST(only_the_prefix_counts) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  for (const char *name : {"fail", "myfail_x", "FAIL_x", "fails_x"}) {
    E2ERunner runner;
    runner.load_script(dir.add(name, "broken\n"));
    run(runner);
    CHECK(runner.has_failed());
    CHECK(runner.results()[0].expected_to_pass);
  }
  E2ERunner plain;
  plain.load_script(dir.add("plain", "ok\n"));
  run(plain);
  CHECK(!plain.has_failed() && plain.results()[0].expected_to_pass);
}

TEST(a_timed_out_expected_failure_counts_like_batch) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  E2ERunner runner;
  runner.set_timeout(0.3f);
  runner.load_script(dir.add("fail_ghost", "ghost\n"));
  run(runner);
  CHECK(runner.is_finished());
  CHECK(!runner.has_failed());
  CHECK(runner.results()[0].passed && runner.results()[0].timed_out);
}

TEST(reloading_does_not_keep_the_other_modes_verdict) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  dir.add("a_bad", "broken\n");
  E2ERunner runner;
  runner.load_scripts_from_directory(dir.directory.string());
  run(runner);
  CHECK(runner.has_failed());
  runner.load_script(dir.add("later", "ok\n"));
  run(runner);
  CHECK(!runner.has_failed());
  CHECK(runner.results().size() == 1 && runner.results()[0].name == "later");
}

int main() { return ui_test::run_registered_tests("E2E fail_ prefix"); }
