// e2e_terminal_wait_test.cpp
// Hanabi #591, the residual: wait_wall, the per-command budget and the
// dispatch barrier all landed, but a wait_until whose budget ran out was
// consumed and the lines below it dispatched anyway. Those lines were
// written on the assumption that the awaited state arrived, so they failed
// against a state that never happened and buried the real failure.
//
// The first three cases are the entry's own controls
// (tests/ui_controls/, control_within_is_a_barrier,
// control_within_fails_at_its_own_deadline_not_at_thirty,
// control_without_within_still_dies_at_thirty), translated from hanabi's
// within= to wait_until. No thread and no sleeping: the awaited state
// arrives after a counted number of evaluations, which is what a worker
// landing late looks like from the runner's side anyway.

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

  // The app under test. `release` is hanabi's latch, `expect_receipt` is
  // the receipt that lands some frames after it, `sentinel` is the trailing
  // line that must never dispatch, and `order` is what actually ran, in the
  // order it ran -- which is the only way to see a barrier from outside.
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
  // Bounded, and the bound is generous rather than tight: how many frames a
  // script takes depends on settle waits, and these cases are about what
  // ran, not when.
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

// control_within_is_a_barrier: release, then a budgeted wait, then the
// assertions that depend on it, with no wait in between. The dependent
// lines must see the state after the receipt, in order.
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

// control_within_fails_at_its_own_deadline_not_at_thirty: a receipt that
// never arrives fails at its own line with the handler's message, not the
// vendor's 30-frame text, and the trailing sentinel never dispatches.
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
  // Its own deadline, so it kept trying long past 30 frames.
  CHECK(f.evaluations > PendingE2ECommand::MAX_FRAMES);
  CHECK(f.log.find("wait_until 1s: expect_receipt: the receipt hasn't "
                   "landed") != std::string::npos);
  CHECK(f.log.find("timed out after 30 frames") == std::string::npos);
  // One error, and the log says why there's nothing below it.
  CHECK(get_command_error_count() == 1);
  CHECK(f.log.find("the script stops here") != std::string::npos);
}

// control_without_within_still_dies_at_thirty: no blanket increase, and no
// terminal failure for an ordinary command either.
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
  // A plain assertion failure isn't terminal: reporting every mismatch in
  // one run is worth more than stopping at the first.
  CHECK(f.ran("sentinel"));
}

// The wall-clock spelling behaves the same. dt is enormous here, so a
// dt-counted budget would expire on the first frame; the receipt arrives
// after a counted number of evaluations instead of after real seconds,
// which keeps the case off the clock.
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

// Ending the script mustn't end the run. The next script in a batch still
// gets its own clean start, and the failure stays attributed to the script
// that had it.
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

// fail_ scripts expect a failure, so terminal has to leave them passing
// rather than turning one reported error into two.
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

// A budget that expires on the last line is just a failed script: there's
// nothing below to skip, and skip_to_next_script has to finish cleanly.
TEST(expiry_on_the_last_line_finishes) {
  RunnerFixture f;
  f.never_arrives = true;
  f.load("wait_until 1 expect_receipt\n");
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(f.runner.has_failed());
  CHECK(get_command_error_count() == 1);
}

// An inner command nobody handles is the other way a budget runs out, and
// it shouldn't dispatch the rest of the script either.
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
