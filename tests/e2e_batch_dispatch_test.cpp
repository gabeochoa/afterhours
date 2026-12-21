// Several commands in one frame, hanabi #646. A host loop, not a unit test
// of a classifier: dispatch, run the real handler pack, render (which is
// what refills the visible text and moves the checkpoint), and count the
// update passes a script actually cost.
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

namespace {

struct Fixture {
  EntityCollection collection;
  SystemManager systems;
  E2ERunner runner;
  int frame = 0;
  std::vector<std::string> texts{"Alpha"};
  std::filesystem::path directory =
      std::filesystem::temp_directory_path() /
      ("afterhours-batch-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()) +
       "-" + std::to_string(reinterpret_cast<uintptr_t>(this)));

  Fixture() {
    EntityHelper::set_default_collection(&collection);
    std::filesystem::create_directory(directory);
    test_input::reset_all();
    reset_command_error_count();
    VisibleTextRegistry::instance().clear();
    register_builtin_handlers(systems);
  }
  ~Fixture() {
    test_input::reset_all();
    reset_command_error_count();
    VisibleTextRegistry::instance().clear();
    EntityHelper::set_default_collection(nullptr);
    std::filesystem::remove_all(directory);
  }
  void finish_registration() {
    register_unknown_handler(systems);
    register_cleanup(systems);
  }
  std::string script(const std::string &text,
                     const std::string &name = "batch.e2e") {
    auto path = directory / name;
    std::ofstream(path) << text;
    return path.string();
  }
  int run(int limit = 600) {
    for (; frame < limit && !runner.is_finished(); ++frame) {
      runner.tick(1.f / 60.f);
      collection.merge_entity_arrays();
      systems.run(1.f / 60.f);
      // The render pass: fresh visible text, new generation.
      auto &registry = VisibleTextRegistry::instance();
      registry.clear();
      for (const auto &t : texts) registry.register_text(t);
      if (on_render) on_render(frame);
    }
    return frame;
  }
  std::function<void(int)> on_render;
};

std::string repeat(const std::string &line, int n) {
  std::string out;
  for (int i = 0; i < n; ++i) out += line + "\n";
  return out;
}

} // namespace

TEST(a_check_run_costs_one_dispatch_and_one_settle) {
  int batched = 0, serial = 0;
  {
    Fixture f;
    f.finish_registration();
    f.runner.load_script(f.script(repeat("expect_text Alpha", 12)));
    batched = f.run();
    CHECK(f.runner.is_finished() && !f.runner.has_failed());
    CHECK(f.runner.largest_batch() == 12);
    CHECK(f.runner.batched_ticks() == 1);
  }
  {
    Fixture f;
    f.finish_registration();
    f.runner.set_batch_dispatch(false);
    f.runner.load_script(f.script(repeat("expect_text Alpha", 12)));
    serial = f.run();
    CHECK(f.runner.is_finished() && !f.runner.has_failed());
    CHECK(f.runner.largest_batch() == 1);
  }
  // The floor the gap is about, measured in update passes.
  std::printf("  12 checks: batched %d frames, serial %d frames\n", batched,
              serial);
  CHECK(batched * 3 < serial);
}

TEST(a_retrying_check_holds_the_barrier_behind_it) {
  Fixture f;
  bool marked = false, marked_early = false;
  register_command(f.systems, "mark_after", [&](PendingE2ECommand &cmd) {
    marked = true;
    marked_early = f.frame < 5;
    cmd.consume();
  });
  f.finish_registration();
  f.on_render = [&](int frame) {
    if (frame == 5) f.texts.push_back("Beta");
  };
  f.runner.load_script(f.script(
      "expect_text Alpha\nexpect_text Beta\nexpect_text Alpha\nmark_after\n"));
  f.run();
  CHECK(f.runner.largest_batch() == 3);
  CHECK(marked && !marked_early);
  CHECK(!f.runner.has_failed());
}

TEST(each_check_times_out_on_its_own_budget) {
  Fixture f;
  f.runner.declare_check_command("expect_never");
  bool marked = false;
  register_command(f.systems, "expect_never", [](PendingE2ECommand &cmd) {
    cmd.retry_with("never landed");
  });
  register_command(f.systems, "mark_after", [&](PendingE2ECommand &cmd) {
    marked = true;
    cmd.consume();
  });
  f.finish_registration();
  f.runner.load_script(
      f.script("expect_text Alpha\nexpect_never\nmark_after\n"));
  f.run();
  CHECK(f.runner.is_finished());
  CHECK(f.runner.has_failed());
  CHECK(get_command_error_count() == 1);
  CHECK(marked); // the script goes on, as a serial timeout let it
}

TEST(absence_and_wait_until_are_barriers) {
  {
    Fixture f;
    f.finish_registration();
    f.runner.load_script(f.script("expect_text Alpha\nexpect_no_text Beta\n"
                                  "expect_text Alpha\n"));
    f.run();
    CHECK(f.runner.largest_batch() == 1);
    CHECK(!f.runner.has_failed());
  }
  {
    Fixture f;
    f.finish_registration();
    f.runner.load_script(
        f.script("wait_until 2 expect_text Alpha\nexpect_text Alpha\n"));
    f.run();
    CHECK(f.runner.largest_batch() == 1);
    CHECK(!f.runner.has_failed());
  }
  {
    Fixture f;
    f.finish_registration();
    f.runner.load_script(f.script(
        "expect_text Alpha\nassert_ui_text \"Beta\" absent\nexpect_text "
        "Alpha\n"));
    // assert_ui_text has no handler in this pack, so it fails unknown --
    // the point is only that it dispatched alone.
    f.run();
    CHECK(f.runner.largest_batch() == 1);
  }
}

TEST(instant_knobs_run_in_script_order) {
  Fixture f;
  int a = 0, b = 0, instant_frame = -1, check_frame = -1;
  f.runner.register_instant_command("set_a", [&](PendingE2ECommand &cmd) {
    instant_frame = f.frame;
    a = cmd.arg_as<int>(0);
  });
  f.runner.register_instant_command("derive_b", [&](PendingE2ECommand &) {
    b = a + 1; // reads what the knob before it wrote
  });
  f.runner.set_property_getter(
      [&](const std::string &k) { return k == "b" ? std::to_string(b) : ""; });
  f.runner.declare_check_command("expect_b");
  register_command(f.systems, "expect_b", [&](PendingE2ECommand &cmd) {
    if (check_frame < 0) check_frame = f.frame;
    cmd.expect(b == 4, "b is not 4");
  });
  f.finish_registration();
  f.runner.load_script(f.script(
      "set_a 3\nderive_b\nwait_frames 0\nvalidate b=4\nexpect_b\n"));
  f.run();
  CHECK(a == 3 && b == 4);
  CHECK(f.runner.largest_batch() == 4);
  // A knob run and a check never share a tick.
  CHECK(check_frame > instant_frame);
  CHECK(!f.runner.has_failed());
}

TEST(an_instant_command_that_retries_fails_by_name) {
  Fixture f;
  f.runner.register_instant_command("not_instant",
                                    [](PendingE2ECommand &cmd) { cmd.retry(); });
  f.finish_registration();
  f.runner.load_script(f.script("not_instant\n"));
  f.run();
  CHECK(f.runner.is_finished());
  CHECK(f.runner.has_failed());
}

TEST(a_barrier_between_checks_splits_the_run) {
  Fixture f;
  int marks = 0;
  register_command(f.systems, "poke", [&](PendingE2ECommand &cmd) {
    ++marks;
    cmd.consume();
  });
  f.finish_registration();
  f.runner.load_script(f.script(repeat("expect_text Alpha", 3) + "poke\n" +
                                repeat("expect_text Alpha", 2)));
  f.run();
  CHECK(f.runner.largest_batch() == 3);
  CHECK(f.runner.batched_ticks() == 2);
  CHECK(marks == 1);
  CHECK(!f.runner.has_failed());
}

TEST(the_cap_and_slow_mode_hold) {
  {
    Fixture f;
    f.finish_registration();
    f.runner.set_batch_dispatch(true, 2);
    f.runner.load_script(f.script(repeat("expect_text Alpha", 5)));
    f.run();
    CHECK(f.runner.largest_batch() == 2);
    CHECK(!f.runner.has_failed());
  }
  {
    Fixture f;
    f.finish_registration();
    f.runner.set_slow_mode(true, 0.f);
    f.runner.load_script(f.script(repeat("expect_text Alpha", 4)));
    f.run();
    CHECK(f.runner.largest_batch() == 1);
  }
}

TEST(an_unknown_declared_check_fails_without_taking_its_neighbours) {
  Fixture f;
  f.runner.declare_check_command("expect_ghost");
  f.finish_registration();
  f.runner.load_script(
      f.script("expect_text Alpha\nexpect_ghost\nexpect_text Alpha\n"));
  f.run();
  CHECK(f.runner.largest_batch() == 3);
  CHECK(f.runner.has_failed());
  CHECK(get_command_error_count() == 1);
}

TEST(a_batch_never_crosses_a_script_boundary) {
  Fixture f;
  f.finish_registration();
  f.script(repeat("expect_text Alpha", 3), "a_first.e2e");
  f.script(repeat("expect_text Alpha", 3), "b_second.e2e");
  f.runner.load_scripts_from_directory(f.directory.string());
  f.run();
  CHECK(f.runner.largest_batch() == 3);
  CHECK(f.runner.results().size() == 2);
  for (const auto &r : f.runner.results()) CHECK(r.passed);
}

int main() { return ui_test::run_registered_tests("e2e_batch_dispatch_test"); }
