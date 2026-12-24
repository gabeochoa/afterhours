#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/terminal_runner.h>

#include <chrono>
#include <fstream>

using namespace afterhours;
using namespace afterhours::testing;

struct Fixture {
  std::filesystem::path dir = std::filesystem::temp_directory_path() /
      ("afterhours-terminal-" + std::to_string(
          std::chrono::steady_clock::now().time_since_epoch().count()));
  terminal::Console console;
  E2ERunner runner;
  std::string spawned;
  int ticks = 0;
  std::unique_ptr<TerminalTestRunner> bridge;
  Fixture() {
    std::filesystem::create_directories(dir / "valley");
    std::ofstream(dir / "valley" / "ridge.e2e")
        << "# spawn: valley\n# timeout: 20s\nwait 2\nok\n";
    std::ofstream(dir / "breaks.e2e") << "broken\n";
    bridge = std::make_unique<TerminalTestRunner>(
        console, runner,
        TerminalTestConfig{
            .script_dir = dir,
            .on_script = [this](const ScriptHeaders &h, const std::filesystem::path &) {
              spawned = h.spawn_location;
              return h.spawn_location != "refused";
            },
            .tick = [this](float dt) {
              ++ticks;
              runner.tick(dt);
              auto &coll = EntityHelper::get_default_collection();
              coll.merge_entity_arrays();
              E2ECommandCleanupSystem cleanup;
              for (auto &e : coll.get_entities()) {
                if (!e || !e->has<PendingE2ECommand>()) continue;
                auto &c = e->get<PendingE2ECommand>();
                if (c.is("ok") || c.is("wait")) c.consume();
                if (c.is("broken")) c.fail("nope");
                cleanup.for_each_with(*e, c, 0.f);
              }
              coll.cleanup();
            }});
    bridge->register_commands();
  }
  ~Fixture() { std::filesystem::remove_all(dir); }
  std::string output() {
    std::string text;
    for (const auto &line : console.output()) text += line.text + "\n";
    return text;
  }
};

TEST(run_a_script_by_name_at_speed) {
  ui_test::ImmTestHarness h;
  Fixture f;
  CHECK(f.console.execute("e2e list").text.find("valley/ridge") !=
        std::string::npos);
  const auto started = f.console.execute("e2e valley/ridge 10");
  CHECK(started.success);
  CHECK(started.text.find("at valley") != std::string::npos);
  CHECK(f.spawned == "valley");
  int frames = 0;
  while (f.bridge->running() && frames < 100) {
    f.bridge->update(1.f / 60.f);
    ++frames;
  }
  CHECK(!f.runner.has_failed());
  CHECK(f.ticks > 100);          // two seconds of script
  CHECK(frames < 30);            // in a fraction of the frames
  CHECK(f.output().find("valley/ridge passed") != std::string::npos);
  CHECK(f.console.execute("e2e status").text.find("passed") !=
        std::string::npos);
}

TEST(names_are_not_paths_and_failures_say_so) {
  ui_test::ImmTestHarness h;
  Fixture f;
  CHECK(!f.console.execute("e2e ../secret").success);
  CHECK(!f.console.execute("e2e /etc/passwd").success);
  CHECK(f.console.execute("e2e missing").text.find("e2e list") !=
        std::string::npos);
  CHECK(!f.console.execute("e2e breaks fast").success);
  CHECK(f.console.execute("e2e breaks").success);
  for (int i = 0; i < 50 && f.bridge->running(); ++i)
    f.bridge->update(1.f / 60.f);
  CHECK(f.output().find("breaks FAILED") != std::string::npos);
}

TEST(stop_and_speed_and_completion) {
  ui_test::ImmTestHarness h;
  Fixture f;
  CHECK(!f.console.execute("e2e stop").success);
  CHECK(f.console.execute("e2e speed 5").success);
  CHECK(f.bridge->speed() == 5.f);
  CHECK(!f.console.execute("e2e speed 0").success);
  f.console.execute("e2e valley/ridge");
  f.bridge->update(1.f / 60.f);
  CHECK(f.bridge->running());
  CHECK(f.console.execute("e2e stop").success);
  CHECK(!f.bridge->running());
  const auto matches = f.console.complete("e2e valley/");
  CHECK(!matches.empty());
  bool named = false;
  for (const auto &m : matches) named |= m.find("ridge") != std::string::npos;
  CHECK(named);
}

int main() { return ui_test::run_registered_tests("terminal_e2e_test"); }
