// Counted evaluations, no sleeping; sentinel must never dispatch.

#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/e2e_testing.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::testing;

struct RunnerFixture {
  EntityCollection collection;
  SystemManager sm;
  E2ERunner runner;
  std::filesystem::path directory =
      std::filesystem::temp_directory_path() /
      ("afterhours-terminal-wait-" + std::to_string(
          std::chrono::steady_clock::now().time_since_epoch().count()));
  int scripts = 0;

  bool released = false;
  int evaluations = 0;
  int arrives_after = 0; // evaluations before the receipt lands
  bool never_arrives = false;
  std::vector<std::string> order;
  std::string log;

  decltype(log_sink_fn) previous_sink = log_sink_fn;
  static inline RunnerFixture *capturing = nullptr;

  RunnerFixture() {
    EntityHelper::set_default_collection(&collection);
    reset_command_error_count();
    test_input::reset_all();
    capturing = this;
    log_sink_fn = [](const char *, const char *message) {
      if (capturing)
        capturing->log += std::string(message) + "\n";
    };
    register_command(sm, "release", [this](PendingE2ECommand &cmd) {
      released = true;
      order.push_back("release");
      cmd.consume();
    });
    register_command(sm, "expect_receipt", [this](PendingE2ECommand &cmd) {
      evaluations++;
      if (never_arrives || !released || evaluations <= arrives_after) {
        cmd.retry_with("expect_receipt: the receipt hasn't landed");
        return;
      }
      order.push_back("expect_receipt");
      cmd.consume();
    });
    register_command(sm, "sentinel", [this](PendingE2ECommand &cmd) {
      order.push_back("sentinel");
      cmd.consume();
    });
    register_command(sm, "note", [this](PendingE2ECommand &cmd) {
      order.push_back(cmd.arg(0));
      cmd.consume();
    });
    register_all_handlers(sm);
    std::filesystem::create_directory(directory);
  }
  ~RunnerFixture() {
    log_sink_fn = previous_sink;
    capturing = nullptr;
    test_input::reset_all();
    EntityHelper::set_default_collection(nullptr);
    std::filesystem::remove_all(directory);
  }

  void load(const std::string &script) {
    const auto path =
        directory / ("case" + std::to_string(scripts++) + ".e2e");
    std::ofstream(path) << script;
    runner.load_script(path.string());
  }
  void load_batch(const std::vector<std::string> &bodies,
                  const std::vector<std::string> &names = {}) {
    const auto batch = directory / "batch";
    std::filesystem::create_directory(batch);
    for (size_t i = 0; i < bodies.size(); i++)
      std::ofstream(batch / ((names.empty() ? std::to_string(i) : names[i]) +
                             ".e2e"))
          << bodies[i];
    runner.load_scripts_from_directory(batch.string());
  }
  void frames(float dt = 1.f / 60.f, int n = 4000) {
    for (int i = 0; i < n && !runner.is_finished(); ++i) {
      runner.tick(dt);
      sm.run(dt);
      test_input::reset_frame();
    }
  }
  bool ran(const std::string &what) const {
    return std::find(order.begin(), order.end(), what) != order.end();
  }
};

TEST(control_budgeted_wait_is_a_barrier) {
  RunnerFixture f;
  f.arrives_after = 90; // well past MAX_FRAMES, well inside the budget
  f.load("release\n"
         "wait_until 10 expect_receipt\n"
         "note after\n"
         "sentinel\n");
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(!f.runner.has_failed());
  CHECK(!f.runner.has_timed_out());
  CHECK(f.order ==
        (std::vector<std::string>{"release", "expect_receipt", "after",
                                  "sentinel"}));
  CHECK(f.evaluations > PendingE2ECommand::MAX_FRAMES);
}

TEST(control_fails_at_its_own_deadline_and_the_sentinel_never_runs) {
  RunnerFixture f;
  f.never_arrives = true;
  f.load("release\n"
         "wait_until 1 expect_receipt\n"
         "sentinel\n");
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(f.runner.has_failed());
  CHECK(!f.runner.has_timed_out());
  CHECK(!f.ran("sentinel"));
  CHECK(f.order == std::vector<std::string>{"release"});
  CHECK(f.evaluations > PendingE2ECommand::MAX_FRAMES);
  CHECK(f.log.find("wait_until 1s: expect_receipt: the receipt hasn't "
                   "landed") != std::string::npos);
  CHECK(f.log.find("timed out after 30 frames") == std::string::npos);
  CHECK(get_command_error_count() == 1);
  CHECK(f.log.find("the script stops here") != std::string::npos);
}

TEST(control_without_a_budget_still_dies_at_thirty) {
  RunnerFixture f;
  f.never_arrives = true;
  f.load("release\n"
         "expect_receipt\n"
         "sentinel\n");
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(f.runner.has_failed());
  CHECK(f.log.find("timed out after 30 frames") != std::string::npos);
  CHECK(f.evaluations <= PendingE2ECommand::MAX_FRAMES + 1);
  CHECK(f.ran("sentinel"));
}

TEST(wait_until_wall_is_terminal_too) {
  RunnerFixture f;
  f.never_arrives = true;
  f.runner.set_timeout(1000.f);
  f.load("release\n"
         "wait_until_wall 0.05 expect_receipt\n"
         "sentinel\n");
  f.frames(100.f);
  CHECK(f.runner.is_finished());
  CHECK(f.runner.has_failed());
  CHECK(!f.ran("sentinel"));
  CHECK(f.log.find("wait_until_wall 0.05s: expect_receipt") !=
        std::string::npos);
  CHECK(get_command_error_count() == 1);
}

TEST(a_terminal_wait_does_not_take_the_next_script_with_it) {
  RunnerFixture f;
  f.never_arrives = true;
  f.load_batch({"release\nwait_until 1 expect_receipt\nsentinel\n",
                "note second\n"});
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(!f.ran("sentinel"));
  CHECK(f.ran("second"));
  const auto results = f.runner.results();
  CHECK(results.size() == 2);
  if (results.size() == 2) {
    CHECK(!results[0].passed);
    CHECK(results[0].error_count == 1);
    CHECK(results[1].passed);
    CHECK(results[1].error_count == 0);
  }
}

TEST(an_expected_failure_script_still_passes) {
  RunnerFixture f;
  f.never_arrives = true;
  f.load_batch({"wait_until 1 expect_receipt\nsentinel\n", "note second\n"},
               {"fail_never_arrives", "z_second"});
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(!f.ran("sentinel"));
  const auto results = f.runner.results();
  CHECK(results.size() == 2);
  if (results.size() == 2) {
    CHECK(results[0].passed);
    CHECK(results[0].error_count == 1);
    CHECK(results[1].passed);
  }
  CHECK(!f.runner.has_failed());
}

TEST(expiry_on_the_last_line_finishes) {
  RunnerFixture f;
  f.never_arrives = true;
  f.load("wait_until 1 expect_receipt\n");
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(f.runner.has_failed());
  CHECK(get_command_error_count() == 1);
}

TEST(an_unhandled_inner_command_is_terminal) {
  RunnerFixture f;
  f.load("wait_until 1 nobody_handles_this\n"
         "sentinel\n");
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(f.runner.has_failed());
  CHECK(!f.ran("sentinel"));
  CHECK(get_command_error_count() == 1);
}

int main() {
  return ui_test::run_registered_tests("E2E terminal budgeted waits (#591)");
}
