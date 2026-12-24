#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/harness.h>
#include <afterhours/src/plugins/e2e_testing/test_results_reader.h>

#include <chrono>
#include <fstream>
#include <stdexcept>

using namespace afterhours;
using namespace afterhours::testing;

struct ScriptDir {
  std::filesystem::path directory = [] {
    static int counter = 0;
    return std::filesystem::temp_directory_path() /
           ("afterhours-manifest-" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()) +
            "-" + std::to_string(counter++));
  }();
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
  std::string path(const std::string &name) {
    return (directory / name).string();
  }
};

static int markers_run = 0;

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
      if (command.is("marker")) {
        markers_run++;
        command.consume();
      }
      if (command.is("broken")) command.fail("broken on purpose");
      cleanup.for_each_with(*e, command, 0.f);
    }
    coll.cleanup();
  }
}

static bool mentions(const TestResultsCheck &check, const std::string &needle) {
  for (const auto &problem : check.problems)
    if (problem.find(needle) != std::string::npos) return true;
  return false;
}

static const ScriptResult *find(const std::vector<ScriptResult> &results,
                                const std::string &id) {
  for (const auto &result : results)
    if (result.id == id) return &result;
  return nullptr;
}

TEST(manifest_lands_at_discovery_and_the_run_completes_it) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  dir.add("a_good", "ok\n");
  dir.add("b_good", "ok\n");
  E2ERunner runner;
  runner.set_requested_mode("headless");
  runner.set_results_path(dir.path("results.json"));
  runner.load_scripts_from_directory(dir.directory.string());

  // This is the file a crashed run leaves behind.
  const std::string early = dir.read("results.json");
  const auto early_check = check_test_results_json(early);
  CHECK(early.find("\"version\": 1") != std::string::npos);
  CHECK(early.find("\"id\": \"e2e:b_good\"") != std::string::npos);
  CHECK(early.find("\"requested_mode\": \"headless\"") != std::string::npos);
  CHECK(early.find("\"complete\": false") != std::string::npos);
  CHECK(early.find("\"not_run\": 2") != std::string::npos);
  CHECK(!early_check.ok() && !early_check.success);
  CHECK(mentions(early_check, "didn't finish"));

  runner.set_actual_mode("headless");
  run(runner);
  const std::string done = dir.read("results.json");
  const auto check = check_test_results_json(done);
  CHECK(check.ok());
  CHECK(check.success && check.complete);
  CHECK(runner.exit_code() == 0);
  CHECK(done.find("\"duration_seconds\": null") == std::string::npos);
}

TEST(truncated_missing_and_unknown_results_dont_pass_the_reader) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  dir.add("a_good", "ok\n");
  dir.add("b_good", "ok\n");
  E2ERunner runner;
  runner.load_scripts_from_directory(dir.directory.string());
  run(runner);
  const std::string valid = test_results_json(runner.report());
  CHECK(check_test_results_json(valid).ok());

  const auto cut = check_test_results_json(valid.substr(0, valid.size() / 2));
  CHECK(!cut.ok() && mentions(cut, "don't parse"));

  // Written whole, but one result is gone: the manifest still knows.
  std::string missing = valid;
  const auto scripts_at = missing.find("\"scripts\"");
  const auto line_at = missing.find("\"name\": \"b_good\"", scripts_at);
  const auto line_start = missing.rfind('\n', line_at);
  const auto line_end = missing.find('\n', line_at);
  missing.erase(line_start, line_end - line_start);
  // Drop the comma the removed line left behind, so the bytes still parse.
  const auto comma = missing.rfind(',', missing.find("\n  ],", scripts_at));
  if (comma != std::string::npos && comma > scripts_at)
    missing.erase(comma, 1);
  const auto lost = check_test_results_json(missing);
  CHECK(!lost.ok());
  CHECK(mentions(lost, "manifest test 'e2e:b_good' has no result"));

  std::string unknown = valid;
  const auto id_at = unknown.find("e2e:b_good", unknown.find("\"scripts\""));
  unknown.replace(id_at, std::string("e2e:b_good").size(), "e2e:ghost");
  const auto ghost = check_test_results_json(unknown);
  CHECK(!ghost.ok());
  CHECK(mentions(ghost, "'e2e:ghost' isn't in the manifest"));

  std::string lying = valid;
  lying.replace(lying.find("\"passed\": 2"), std::string("\"passed\": 2").size(),
                "\"passed\": 7");
  CHECK(mentions(check_test_results_json(lying), "\"passed\" doesn't match"));

  std::string future = valid;
  future.replace(future.find("\"version\": 1"),
                 std::string("\"version\": 1").size(), "\"version\": 9");
  CHECK(mentions(check_test_results_json(future), "manifest version 9"));

  CHECK(mentions(check_test_results_json("{\"scripts\": []}"),
                 "no discovery manifest"));
}

TEST(empty_discovery_and_empty_scripts_still_fail) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  E2ERunner empty;
  empty.set_results_path(dir.path("empty.json"));
  empty.load_scripts_from_directory(dir.directory.string());
  CHECK(empty.has_failed());
  CHECK(empty.exit_code() == 1);
  const auto check = check_test_results_json(dir.read("empty.json"));
  CHECK(!check.ok() && !check.success);
  CHECK(mentions(check, "no tests were discovered"));
  CHECK(test_results_junit_xml(empty.report()).find(
            "classname=\"afterhours.runner\"") != std::string::npos);

  dir.add("a_hollow", "# only a comment\n");
  dir.add("b_good", "ok\n");
  E2ERunner runner;
  runner.load_scripts_from_directory(dir.directory.string());
  run(runner);
  const auto results = runner.results();
  CHECK(results.size() == 2);
  CHECK(results[0].status == TestStatus::Error);
  CHECK(results[0].message.find("no commands") != std::string::npos);
  CHECK(results[1].passed);
  CHECK(runner.exit_code() == 1);
}

TEST(skips_dont_run_and_their_reasons_survive_both_writers) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  markers_run = 0;
  dir.add("a_needs_gpu", "marker\nbroken\n");
  dir.add("b_good", "ok\n");
  E2ERunner runner;
  runner.load_scripts_from_directory(dir.directory.string());
  CHECK(runner.skip_test("e2e:a_needs_gpu", "no GPU on this box"));
  CHECK(!runner.skip_test("e2e:b_good", ""));
  run(runner);

  CHECK(markers_run == 0);
  const auto report = runner.report();
  // The reasonless skip attempt is a run error, so this run isn't green;
  // the skip itself is.
  CHECK(report.tests[0].status == TestStatus::Skipped);
  CHECK(report.tests[0].skip_reason == "no GPU on this box");
  CHECK(report.tests[1].passed);
  CHECK(!report.run_errors.empty());
  const std::string json = test_results_json(report);
  const std::string junit = test_results_junit_xml(report);
  CHECK(json.find("\"skip_reason\": \"no GPU on this box\"") !=
        std::string::npos);
  CHECK(json.find("\"skipped\": 1") != std::string::npos);
  CHECK(junit.find("<skipped message=\"no GPU on this box\"/>") !=
        std::string::npos);

  E2ERunner clean;
  clean.load_scripts_from_directory(dir.directory.string());
  CHECK(clean.skip_test("e2e:a_needs_gpu", "no GPU on this box"));
  run(clean);
  CHECK(clean.exit_code() == 0);
  CHECK(check_test_results_json(test_results_json(clean.report())).ok());

  E2ERunner typo;
  typo.load_scripts_from_directory(dir.directory.string());
  CHECK(!typo.skip_test("e2e:a_needs_gup", "typo"));
  run(typo);
  CHECK(typo.exit_code() == 1);
  CHECK(mentions(check_test_results_json(test_results_json(typo.report())),
                 "discovery never found"));
}

TEST(native_tests_share_the_suite_and_the_exit_code) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  dir.add("menu", "ok\n");
  E2ERunner runner;
  runner.load_scripts_from_directory(dir.directory.string());
  CHECK(runner.register_native_test("save_roundtrip", [](NativeTestContext &t) {
    t.check(1 + 1 == 2, "arithmetic");
  }));
  CHECK(runner.register_native_test("needs_display", [](NativeTestContext &t) {
    t.skip("no display");
  }));
  run(runner);
  // Scripts done, native tests owed: not complete, not green.
  CHECK(runner.is_finished());
  CHECK(!runner.has_failed());
  CHECK(!runner.report().is_complete());
  CHECK(runner.exit_code() == 1);

  runner.run_native_tests();
  const auto results = runner.results();
  CHECK(results.size() == 3);
  CHECK(results[0].id == "e2e:menu" && results[0].passed);
  CHECK(results[1].id == "native:save_roundtrip" && results[1].passed);
  CHECK(results[1].duration_seconds.has_value());
  CHECK(results[2].status == TestStatus::Skipped);
  CHECK(results[2].skip_reason == "no display");
  CHECK(runner.exit_code() == 0);
  CHECK(check_test_results_json(test_results_json(runner.report())).ok());
  CHECK(test_results_junit_xml(runner.report())
            .find("classname=\"native\" name=\"save_roundtrip\"") !=
        std::string::npos);

  // Running them again doesn't rerun anything.
  runner.run_native_tests();
  CHECK(runner.exit_code() == 0);
}

TEST(native_failures_and_exceptions_are_told_apart) {
  E2ERunner runner;
  runner.register_native_test("wrong", [](NativeTestContext &t) {
    t.fail("score was 3");
    t.check(false, "and the name was empty");
  });
  runner.register_native_test("throws", [](NativeTestContext &) {
    throw std::runtime_error("save file vanished");
  });
  runner.register_native_test("throws_an_int",
                              [](NativeTestContext &) { throw 42; });
  runner.register_native_test("fine", [](NativeTestContext &) {});
  runner.run_native_tests();

  const auto results = runner.results();
  CHECK(results.size() == 4);
  CHECK(results[0].status == TestStatus::Failed);
  CHECK(results[0].error_count == 2);
  CHECK(results[0].message == "score was 3; and the name was empty");
  CHECK(results[1].status == TestStatus::Error);
  CHECK(results[1].message.find("save file vanished") != std::string::npos);
  CHECK(results[2].status == TestStatus::Error);
  CHECK(results[3].passed);
  CHECK(runner.has_failed());
  CHECK(runner.exit_code() == 1);

  const std::string junit = test_results_junit_xml(runner.report());
  CHECK(junit.find("failures=\"1\" errors=\"2\"") != std::string::npos);
  CHECK(junit.find("<failure message=\"score was 3") != std::string::npos);

  E2ERunner duplicate;
  CHECK(duplicate.register_native_test("same", [](NativeTestContext &) {}));
  CHECK(!duplicate.register_native_test("same", [](NativeTestContext &) {}));
  duplicate.run_native_tests();
  CHECK(duplicate.results().size() == 1);
  CHECK(duplicate.exit_code() == 1);
}

TEST(expected_failures_parse_errors_and_mode_mismatches) {
  ui_test::ImmTestHarness h;
  ScriptDir dir;
  dir.add("a_good", "ok\n");
  dir.add("fail_known", "broken\n");
  E2ERunner runner;
  runner.load_scripts_from_directory(dir.directory.string());
  run(runner);
  const auto all = runner.results();
  const auto *known = find(all, "e2e:fail_known");
  CHECK(known && known->passed);
  CHECK(known && known->message.find("failed as expected") == 0);
  CHECK(runner.exit_code() == 0);
  CHECK(test_results_junit_xml(runner.report())
            .find("<system-out>failed as expected (1 error)</system-out>") !=
        std::string::npos);

  ScriptDir other;
  other.add("fail_fixed", "ok\n");
  other.add("z_unparsable", "type \"unterminated\n");
  E2ERunner second;
  second.load_scripts_from_directory(other.directory.string());
  run(second);
  const auto results = second.results();
  CHECK(results[0].status == TestStatus::Failed);
  CHECK(results[0].message.find("expected to fail") == 0);
  CHECK(results[1].status == TestStatus::Error);
  CHECK(results[1].message.find("wouldn't parse") != std::string::npos);

  E2ERunner mismatched;
  mismatched.set_requested_mode("headless");
  mismatched.set_actual_mode("windowed");
  mismatched.load_script(dir.add("solo", "ok\n"));
  run(mismatched);
  CHECK(mismatched.results()[0].passed);
  CHECK(mismatched.has_failed());
  CHECK(mismatched.exit_code() == 1);
  CHECK(mentions(
      check_test_results_json(test_results_json(mismatched.report())),
      "requested headless mode, ran in windowed mode"));
}

TEST(junit_output_is_exact_including_escaping) {
  TestRunReport report;
  report.requested_mode = "headless";
  report.actual_mode = "headless";
  report.finished = true;

  ScriptResult menu;
  menu.id = "e2e:menu";
  menu.name = "menu";
  menu.path = "scripts/menu.e2e";
  menu.set_status(TestStatus::Passed);
  menu.duration_seconds = 0.5;
  report.tests.push_back(menu);

  ScriptResult nasty;
  nasty.id = "native:nasty";
  nasty.kind = TestKind::Native;
  nasty.name = "a<b & \"c\" 'd' >e";
  nasty.set_status(TestStatus::Failed);
  nasty.error_count = 1;
  nasty.message = std::string("x < y & \"z\"") + '\x01' + "\tline\n";
  nasty.duration_seconds = 0.25;
  report.tests.push_back(nasty);

  ScriptResult slow;
  slow.id = "e2e:slow";
  slow.name = "slow";
  slow.path = "scripts/slow.e2e";
  slow.set_status(TestStatus::TimedOut);
  slow.error_count = 1;
  slow.message = "timed out";
  report.tests.push_back(slow);

  ScriptResult gpu;
  gpu.id = "native:gpu";
  gpu.kind = TestKind::Native;
  gpu.name = "gpu";
  gpu.set_status(TestStatus::Skipped);
  gpu.skip_reason = "no <gpu> & no \"display\"";
  report.tests.push_back(gpu);

  const std::string expected =
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      "<testsuite name=\"afterhours\" tests=\"4\" failures=\"1\" errors=\"1\" "
      "skipped=\"1\">\n"
      "  <properties>\n"
      "    <property name=\"manifest_version\" value=\"1\"/>\n"
      "    <property name=\"requested_mode\" value=\"headless\"/>\n"
      "    <property name=\"actual_mode\" value=\"headless\"/>\n"
      "    <property name=\"complete\" value=\"true\"/>\n"
      "  </properties>\n"
      "  <testcase classname=\"e2e\" name=\"menu\" "
      "file=\"scripts/menu.e2e\" time=\"0.500000\"/>\n"
      "  <testcase classname=\"native\" "
      "name=\"a&lt;b &amp; &quot;c&quot; &apos;d&apos; &gt;e\" "
      "time=\"0.250000\">\n"
      "    <failure message=\"x &lt; y &amp; &quot;z&quot;\xEF\xBF\xBD"
      "&#9;line&#10;\" type=\"failure\"/>\n"
      "  </testcase>\n"
      "  <testcase classname=\"e2e\" name=\"slow\" "
      "file=\"scripts/slow.e2e\">\n"
      "    <error message=\"timed out\" type=\"timeout\"/>\n"
      "  </testcase>\n"
      "  <testcase classname=\"native\" name=\"gpu\">\n"
      "    <skipped message=\"no &lt;gpu&gt; &amp; no &quot;display&quot;\"/>\n"
      "  </testcase>\n"
      "</testsuite>\n";
  const std::string got = test_results_junit_xml(report);
  if (got != expected)
    std::fprintf(stderr, "        got:\n%s\n", got.c_str());
  CHECK(got == expected);
  // No suite time: two tests weren't timed, and a partial sum would lie.
  CHECK(got.find("skipped=\"1\" time=") == std::string::npos);
}

TEST(json_escaping_survives_controls_and_broken_utf8) {
  TestRunReport report;
  report.finished = true;
  ScriptResult test;
  test.id = "native:odd";
  test.kind = TestKind::Native;
  test.name = std::string("quote\" back\\ ") + '\x01' + "\xC3\x28 caf\xC3\xA9";
  test.set_status(TestStatus::Passed);
  report.tests.push_back(test);
  const std::string json = test_results_json(report);
  CHECK(json.find("quote\\\" back\\\\ \\u0001\xEF\xBF\xBD( caf\xC3\xA9") !=
        std::string::npos);
  CHECK(check_test_results_json(json).ok());
}

TEST(results_flags_reach_the_runner) {
  char a0[] = "game", a1[] = "--results-junit", a2[] = "/tmp/r.xml";
  char a3[] = "--headless";
  char *argv[] = {a0, a1, a2, a3};
  const auto args = parse_e2e_args(4, argv);
  CHECK(args.results_junit == "/tmp/r.xml");
  E2ERunner runner;
  configure_runner(runner, args);
  CHECK(runner.report().requested_mode == "headless");
}

int main() { return ui_test::run_registered_tests("E2E test manifest"); }
