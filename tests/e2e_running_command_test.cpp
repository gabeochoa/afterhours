#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"

#include <afterhours/src/plugins/e2e_testing/command_registry.h>
#include <afterhours/src/plugins/e2e_testing/e2e_testing.h>
#include <afterhours/src/plugins/e2e_testing/runner.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

using namespace afterhours;
using namespace afterhours::testing;

namespace {

struct Fixture {
  EntityCollection collection;
  std::filesystem::path directory =
      std::filesystem::temp_directory_path() /
      ("afterhours-running-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));

  Fixture() {
    EntityHelper::set_default_collection(&collection);
    std::filesystem::create_directory(directory);
    test_input::reset_all();
    reset_command_error_count();
  }
  ~Fixture() {
    test_input::reset_all();
    reset_command_error_count();
    EntityHelper::set_default_collection(nullptr);
    std::filesystem::remove_all(directory);
  }

  std::string script(const std::string &text) {
    auto path = directory / "running.e2e";
    std::ofstream(path) << text;
    return path.string();
  }

  PendingE2ECommand &pending(const std::string &name,
                             std::vector<std::string> args = {}) {
    Entity &e = collection.createEntity();
    auto &cmd = e.addComponent<PendingE2ECommand>();
    cmd.name = name;
    cmd.args = std::move(args);
    collection.merge_entity_arrays();
    return cmd;
  }
};

Entity &entity_of(EntityCollection &coll, PendingE2ECommand &wanted) {
  for (auto &e : coll.get_entities())
    if (e && e->has<PendingE2ECommand>() &&
        &e->get<PendingE2ECommand>() == &wanted)
      return *e;
  return *coll.get_entities().front();
}

} // namespace

// The whole point: a side-effect command that holds input for a second and a
// half runs to completion through the real runner and handler pack. It needs
// no name in a timeout whitelist and nobody resets frames_alive.
TEST(a_running_command_holds_dispatch_and_releases_on_completion) {
  Fixture f;
  E2ERunner runner;
  runner.load_script(f.script("walk_to pond\nnote_arrival\n"));

  SystemManager systems;
  int starts = 0, releases = 0, calls = 0, frames_at_end = 0;
  bool arrival_seen = false, arrival_before_completion = false;
  bool key_held_while_running = false;
  register_command(systems, "walk_to", [&](PendingE2ECommand &cmd) {
    if (cmd.start_running(5.f, [&] {
          releases++;
          input_injector::set_key_up(keys::W);
        })) {
      starts++;
      input_injector::set_key_down(keys::W);
    }
    calls++;
    key_held_while_running =
        key_held_while_running || input_injector::is_key_down(keys::W);
    cmd.report_progress(std::format("{}m from {}", 90 - calls, cmd.arg(0)));
    if (calls >= 90) {
      frames_at_end = cmd.frames_alive;
      cmd.consume();
    }
  });
  register_command(systems, "note_arrival", [&](PendingE2ECommand &cmd) {
    arrival_before_completion = arrival_before_completion || calls < 90;
    arrival_seen = true;
    cmd.consume();
  });
  register_unknown_handler(systems);
  register_cleanup(systems);

  std::optional<E2ERunner::RunningCommandInfo> midway;
  for (int frame = 0; frame < 400 && !runner.is_finished(); ++frame) {
    runner.tick(1.f / 60.f);
    f.collection.merge_entity_arrays();
    systems.run(1.f / 60.f);
    if (frame == 40) midway = runner.running_command();
  }

  CHECK(runner.is_finished());
  CHECK(!runner.has_failed());
  CHECK(starts == 1);
  CHECK(calls == 90);
  CHECK(frames_at_end > PendingE2ECommand::MAX_FRAMES);
  CHECK(arrival_seen && !arrival_before_completion);
  CHECK(key_held_while_running);
  CHECK(releases == 1);
  CHECK(!input_injector::is_key_down(keys::W));
  CHECK(midway.has_value());
  if (midway) {
    CHECK(midway->name == "walk_to");
    CHECK(midway->line_number == 1);
    CHECK(midway->progress.find("m from pond") != std::string::npos);
    CHECK(midway->timeout_seconds == 5.f);
    CHECK(midway->elapsed_seconds > 0.5f);
    CHECK(midway->frames_alive > PendingE2ECommand::MAX_FRAMES);
  }
  CHECK(!runner.running_command().has_value());
}

TEST(a_running_timeout_releases_and_names_the_last_progress) {
  Fixture f;
  auto &cmd = f.pending("walk_to", {"pond"});
  Entity &e = entity_of(f.collection, cmd);
  int releases = 0;
  CHECK(cmd.start_running(0.5f, [&] {
    releases++;
    input_injector::set_key_up(keys::W);
  }));
  input_injector::set_key_down(keys::W);
  E2ECommandCleanupSystem cleanup;
  for (int i = 0; i < 10 && !cmd.is_consumed(); ++i) {
    cmd.report_progress("12m from pond, facing a fence");
    cleanup.for_each_with(e, cmd, 0.1f);
  }
  CHECK(cmd.is_consumed() && !cmd.succeeded());
  CHECK(cmd.frames_alive == 5);
  CHECK(cmd.error_message.find("walk_to") != std::string::npos);
  CHECK(cmd.error_message.find("pond") != std::string::npos);
  CHECK(cmd.error_message.find("0.5s") != std::string::npos);
  CHECK(cmd.error_message.find("12m from pond, facing a fence") !=
        std::string::npos);
  CHECK(get_command_error_count() == 1);
  CHECK(e.cleanup);
  CHECK(releases == 1);
  CHECK(!input_injector::is_key_down(keys::W));

  // Terminal calls after the timeout cleanup can't release a second time.
  cmd.consume();
  cmd.cancel();
  CHECK(releases == 1);
}

TEST(completing_on_the_deadline_frame_beats_the_running_timeout) {
  Fixture f;
  auto &cmd = f.pending("walk_to");
  Entity &e = entity_of(f.collection, cmd);
  int releases = 0;
  CHECK(cmd.start_running(0.3f, [&] { releases++; }));
  E2ECommandCleanupSystem cleanup;
  cleanup.for_each_with(e, cmd, 0.1f);
  cleanup.for_each_with(e, cmd, 0.1f);
  CHECK(cmd.is_running());
  cmd.consume();
  cleanup.for_each_with(e, cmd, 0.1f);
  CHECK(cmd.succeeded());
  CHECK(get_command_error_count() == 0);
  CHECK(releases == 1);
}

TEST(handler_failure_and_cancel_each_release_exactly_once) {
  Fixture f;
  E2ECommandCleanupSystem cleanup;

  auto &failed = f.pending("walk_to");
  int failed_releases = 0;
  CHECK(failed.start_running(5.f, [&] { failed_releases++; }));
  failed.fail("the path is blocked");
  cleanup.for_each_with(entity_of(f.collection, failed), failed, 0.1f);
  CHECK(!failed.succeeded());
  CHECK(failed_releases == 1);
  CHECK(get_command_error_count() == 1);

  auto &cancelled = f.pending("walk_to");
  int cancelled_releases = 0;
  CHECK(cancelled.start_running(5.f, [&] { cancelled_releases++; }));
  cancelled.report_progress("halfway there");
  cancelled.cancel("host gave up");
  CHECK(cancelled.is_consumed() && cancelled.was_cancelled());
  CHECK(cancelled.error_message == "host gave up");
  // Cancellation isn't a command failure, so cleanup can't charge the
  // script that follows for it.
  cleanup.for_each_with(entity_of(f.collection, cancelled), cancelled, 0.1f);
  CHECK(get_command_error_count() == 1);
  cancelled.cancel();
  CHECK(cancelled_releases == 1);
}

TEST(script_timeout_skip_and_reset_all_cancel_a_running_command) {
  // Script timeout, with the progress in the log instead of the misleading
  // "nothing consumed it, is the pack registered?" line.
  {
    Fixture f;
    static std::string captured;
    captured.clear();
    const auto previous = log_sink_fn;
    log_sink_fn = [](const char *, const char *message) {
      captured += message;
      captured += "\n";
    };
    E2ERunner runner;
    runner.load_script(f.script("walk_to pond\n"));
    runner.set_timeout(0.25f);
    SystemManager systems;
    int releases = 0, starts = 0;
    register_command(systems, "walk_to", [&](PendingE2ECommand &cmd) {
      if (cmd.start_running(60.f, [&] { releases++; })) starts++;
      cmd.report_progress("12m from pond");
    });
    register_unknown_handler(systems);
    register_cleanup(systems);
    for (int frame = 0; frame < 20 && !runner.is_finished(); ++frame) {
      runner.tick(0.1f);
      f.collection.merge_entity_arrays();
      systems.run(0.1f);
    }
    log_sink_fn = previous;
    CHECK(runner.has_timed_out());
    CHECK(starts == 1);
    CHECK(releases == 1);
    CHECK(get_command_error_count() == 0); // the script timeout is the error
    CHECK(captured.find("still running") != std::string::npos);
    CHECK(captured.find("12m from pond") != std::string::npos);
    CHECK(captured.find("nothing consumed") == std::string::npos);
    CHECK(captured.find("so yours never ran") == std::string::npos);
  }

  // Skipping the script.
  {
    Fixture f;
    auto &cmd = f.pending("walk_to");
    int releases = 0;
    CHECK(cmd.start_running(60.f, [&] {
      releases++;
      input_injector::set_key_up(keys::W);
    }));
    input_injector::set_key_down(keys::W);
    E2ERunner runner;
    runner.skip_current_script();
    CHECK(cmd.was_cancelled());
    CHECK(releases == 1);
    CHECK(!input_injector::is_key_down(keys::W));
    E2ECommandCleanupSystem{}.for_each_with(entity_of(f.collection, cmd), cmd,
                                            0.1f);
    CHECK(get_command_error_count() == 0);
  }

  // A batch script timeout cancels the walk and the next script starts
  // clean, with no held key and no error carried over.
  {
    Fixture f;
    std::ofstream(f.directory / "a_walk.e2e") << "walk_to pond\n";
    std::ofstream(f.directory / "b_poke.e2e") << "poke\n";
    E2ERunner runner;
    runner.load_scripts_from_directory(f.directory.string());
    runner.set_timeout(0.25f);
    SystemManager systems;
    int releases = 0;
    bool poked = false, key_down_at_poke = false;
    register_command(systems, "walk_to", [&](PendingE2ECommand &cmd) {
      if (cmd.start_running(60.f, [&] {
            releases++;
            input_injector::set_key_up(keys::W);
          }))
        input_injector::set_key_down(keys::W);
      cmd.report_progress("12m from pond");
    });
    register_command(systems, "poke", [&](PendingE2ECommand &cmd) {
      poked = true;
      key_down_at_poke = input_injector::is_key_down(keys::W);
      cmd.consume();
    });
    register_unknown_handler(systems);
    register_cleanup(systems);
    for (int frame = 0; frame < 100 && !runner.is_finished(); ++frame) {
      runner.tick(0.1f);
      f.collection.merge_entity_arrays();
      systems.run(0.1f);
    }
    CHECK(runner.is_finished());
    CHECK(releases == 1);
    CHECK(poked && !key_down_at_poke);
    const auto results = runner.results();
    CHECK(results.size() == 2);
    if (results.size() == 2) {
      CHECK(!results[0].passed && results[0].timed_out);
      CHECK(results[0].error_count == 1);
      CHECK(results[1].passed && results[1].error_count == 0);
    }
  }

  // Loading over a run still in flight, which goes through reset().
  {
    Fixture f;
    E2ERunner runner;
    runner.load_script(f.script("walk_to pond\n"));
    runner.tick(0.1f);
    f.collection.merge_entity_arrays();
    PendingE2ECommand *running = nullptr;
    for (auto &e : f.collection.get_entities())
      if (e && e->has<PendingE2ECommand>())
        running = &e->get<PendingE2ECommand>();
    CHECK(running != nullptr);
    if (!running) return;
    int releases = 0;
    CHECK(running->start_running(60.f, [&] { releases++; }));
    runner.reset();
    CHECK(running->was_cancelled());
    CHECK(releases == 1);
  }
}

// wait_until keeps its check semantics, and a command that started running
// drops out of them: rearming a side effect would start it a second time.
TEST(wait_until_rearms_checks_but_never_a_running_command) {
  Fixture f;
  E2ECommandCleanupSystem cleanup;

  auto &check_cmd = f.pending("expect_rope_state");
  check_cmd.wait_until_seconds = check_cmd.retry_budget = 1.f;
  check_cmd.fail("rope is Holding");
  cleanup.for_each_with(entity_of(f.collection, check_cmd), check_cmd, 0.1f);
  CHECK(!check_cmd.is_consumed());
  CHECK(check_cmd.frames_alive == 0);
  check_cmd.consume();

  auto &running = f.pending("walk_to", {"pond"});
  running.wait_until_seconds = running.retry_budget = 10.f;
  Entity &e = entity_of(f.collection, running);
  int starts = 0, releases = 0;
  for (int i = 0; i < 3; ++i) {
    if (running.start_running(5.f, [&] { releases++; })) starts++;
    cleanup.for_each_with(e, running, 0.1f);
  }
  CHECK(starts == 1);
  CHECK(running.is_running());
  CHECK(running.frames_alive == 3); // cleanup didn't rearm it back to zero
  running.fail("the path is blocked");
  cleanup.for_each_with(e, running, 0.1f);
  CHECK(running.is_consumed() && !running.succeeded());
  CHECK(running.error_message == "the path is blocked");
  CHECK(running.frames_alive == 3);
  CHECK(get_command_error_count() == 1);
  CHECK(releases == 1);

  // The running budget also wins over a longer wait_until around it.
  reset_command_error_count();
  auto &timed = f.pending("walk_to", {"pond"});
  timed.wait_until_seconds = timed.retry_budget = 10.f;
  Entity &te = entity_of(f.collection, timed);
  CHECK(timed.start_running(0.2f));
  timed.report_progress("still walking");
  for (int i = 0; i < 5 && !timed.is_consumed(); ++i)
    cleanup.for_each_with(te, timed, 0.1f);
  CHECK(timed.is_consumed() && !timed.succeeded());
  CHECK(timed.error_message.find("0.2s") != std::string::npos);
  CHECK(get_command_error_count() == 1);
}

TEST(starting_twice_or_retrying_cannot_lose_the_running_contract) {
  Fixture f;
  auto &cmd = f.pending("walk_to");
  int first_releases = 0, second_releases = 0;
  CHECK(cmd.start_running(5.f, [&] { first_releases++; }));
  CHECK(!cmd.start_running(0.1f, [&] { second_releases++; }));
  CHECK(cmd.running_timeout_seconds == 5.f);

  // A stray retry from a shared helper doesn't demote it back to a check
  // with a 30-frame timeout, and the unknown handler leaves it alone.
  cmd.retry_with("not there yet");
  CHECK(cmd.is_running());
  HandleUnknownCommand{}.for_each_with(entity_of(f.collection, cmd), cmd, 0.f);
  CHECK(cmd.is_running());

  cmd.cancel();
  CHECK(first_releases == 1);
  CHECK(second_releases == 0);
  CHECK(!cmd.start_running(5.f)); // consumed commands don't restart

  // A timeout of zero leaves the script timeout as the only bound.
  auto &unbounded = f.pending("walk_to");
  CHECK(unbounded.start_running(0.f));
  E2ECommandCleanupSystem cleanup;
  for (int i = 0; i < 20; ++i)
    cleanup.for_each_with(entity_of(f.collection, unbounded), unbounded, 1.f);
  CHECK(unbounded.is_running());
  CHECK(unbounded.frames_alive == 20);
  CHECK(unbounded.running_elapsed_seconds == 20.f);
  unbounded.consume();
}

TEST(on_args_does_not_consume_a_command_that_started_running) {
  Fixture f;
  CommandRegistry registry;
  int starts = 0;
  registry.on_args("walk_to", 1, "walk_to TARGET",
                   [&](PendingE2ECommand &cmd) {
                     if (cmd.start_running(5.f)) starts++;
                   });
  auto &cmd = f.pending("walk_to", {"pond"});
  registry.for_each_with(entity_of(f.collection, cmd), cmd, 0.1f);
  CHECK(cmd.is_running());
  registry.for_each_with(entity_of(f.collection, cmd), cmd, 0.1f);
  CHECK(cmd.is_running() && starts == 1);
  cmd.consume();

  // Ordinary one-shot on_args handlers still get consumed for free.
  CommandRegistry plain;
  plain.on_args("poke", 0, "poke", [](PendingE2ECommand &) {});
  auto &poke = f.pending("poke");
  plain.for_each_with(entity_of(f.collection, poke), poke, 0.1f);
  CHECK(poke.is_consumed() && poke.succeeded());
}

int main() { return ui_test::run_registered_tests("E2E running commands"); }
