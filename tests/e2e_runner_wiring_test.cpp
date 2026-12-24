// A hand-wired, non-UI game loop: E2ERunner plus the game's own
// SystemManager, with no E2EApp and none of the wiring calls toss had to
// rediscover (no set_test_mode, no reset_frame, no registry clear in the
// loop). Injected input has to reach gameplay, and expect_text has to
// judge the text the hand-drawn HUD registered.
#define AFTER_HOURS_ENABLE_E2E_TESTING
#include <afterhours/src/plugins/e2e_testing/app.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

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

struct TempDir {
  std::filesystem::path path =
      std::filesystem::temp_directory_path() /
      ("ah-runner-wiring-" +
       std::to_string(std::chrono::steady_clock::now()
                          .time_since_epoch()
                          .count()));
  TempDir() { std::filesystem::create_directories(path); }
  ~TempDir() { std::filesystem::remove_all(path); }
  std::string script(const std::string &name, const std::string &text) {
    auto p = path / (name + ".e2e");
    std::ofstream(p) << text;
    return p.string();
  }
};

// Between cases only. The loops under test never call any of this.
static void isolate() {
  test_input::detail::test_mode = false;
  test_input::reset_all();
  reset_command_error_count();
  VisibleTextRegistry::instance().clear();
}

int main() {
  printf("=== E2ERunner wiring ===\n\n");
  TempDir tmp;
  EntityCollection collection;
  EntityHelper::set_default_collection(&collection);

  // The toss shape, in a fresh process state: handlers and gameplay on one
  // manager, a render system that registers its own HUD text, and a loop
  // that only ticks the runner and runs the manager.
  {
    E2ERunner runner;
    runner.load_script(tmp.script("hand_wired",
                                  "click 10 20\n"
                                  "key SPACE\n"
                                  "expect_text Score 1 clicks 1\n"
                                  "key SPACE\n"
                                  "expect_text Score 2 clicks 1\n"));
    check(test_input::detail::test_mode,
          "loading a script enables test input");

    SystemManager systems;
    register_all_handlers(systems);
    int score = 0, clicks = 0, renders = 0;
    systems.register_update_system([&](float) {
      if (graphics::is_mouse_button_pressed(0))
        clicks++;
      if (graphics::is_key_pressed(keys::SPACE))
        score++;
    });
    systems.register_render_system([&](float) {
      renders++;
      VisibleTextRegistry::instance().register_text(
          std::format("Score {} clicks {}", score, clicks));
    });
    SystemManager overlay;
    overlay.register_render_system([](float) {
      VisibleTextRegistry::instance().register_text("Overlay");
    });
    for (int i = 0; i < 600 && !runner.is_finished(); i++) {
      runner.tick(1.f / 60.f);
      systems.run(1.f / 60.f);
      overlay.render_all(1.f / 60.f);
    }
    printf("  hand-wired: score=%d clicks=%d renders=%d texts=%zu failed=%d\n",
           score, clicks, renders,
           VisibleTextRegistry::instance().get_texts().size(),
           runner.has_failed() ? 1 : 0);
    check(runner.is_finished(), "the script finishes");
    check(score == 2 && clicks == 1,
          "gameplay receives both keys and exactly one click");
    check(!runner.has_failed(), "both expect_text assertions pass");
    const auto texts = VisibleTextRegistry::instance().get_texts();
    check(texts.size() == 2 && texts[0] == "Score 2 clicks 1" &&
              texts[1] == "Overlay",
          "the registry holds the latest frame from both managers, not "
          "every frame either of them drew");
  }

  // Honest timeouts: no render at all is a different fault from a render
  // that did not contain the text, and the message says which one happened.
  {
    isolate();
    Entity &e = collection.createEntity();
    auto &cmd = e.addComponent<PendingE2ECommand>();
    cmd.name = "expect_text";
    cmd.args = {"Never judged"};
    cmd.seen_render =
        static_cast<long long>(VisibleTextRegistry::instance().generation());
    VisibleTextRegistry::instance().register_text("Never judged");
    E2ECommandCleanupSystem cleanup;
    for (int i = 0; i <= PendingE2ECommand::MAX_FRAMES; i++) {
      cmd.retry();
      cleanup.for_each_with(e, cmd, 0.f);
    }
    printf("  no-render timeout: %s\n", cmd.error_message.c_str());
    check(cmd.is_consumed() && !cmd.succeeded(), "no render still fails");
    check(cmd.error_message.find("No render happened") != std::string::npos,
          "the timeout says no render happened");
    check(cmd.error_message.find("Text not found") == std::string::npos,
          "and does not claim the text was judged and missing");
    e.cleanup = true;
    collection.cleanup();
  }
  {
    isolate();
    Entity &e = collection.createEntity();
    auto &cmd = e.addComponent<PendingE2ECommand>();
    cmd.name = "expect_text";
    cmd.args = {"Absent"};
    cmd.seen_render =
        static_cast<long long>(VisibleTextRegistry::instance().generation());
    VisibleTextRegistry::instance().clear(); // a render lands...
    VisibleTextRegistry::instance().register_text("Present");
    E2ECommandCleanupSystem cleanup;
    for (int i = 0; i <= PendingE2ECommand::MAX_FRAMES; i++) {
      cmd.retry();
      cleanup.for_each_with(e, cmd, 0.f);
    }
    check(cmd.error_message.find("Text not found: 'Absent'") !=
              std::string::npos,
          "a rendered miss still reports the missing text");
    check(cmd.error_message.find("Present") != std::string::npos,
          "with what the render actually contained");
    e.cleanup = true;
    collection.cleanup();
  }

  // A host that already pumps reset_frame() itself keeps working: a
  // second reset in the same frame would spend the press before
  // gameplay reads it, so the score proves the runner stood down.
  {
    isolate();
    E2ERunner runner;
    runner.load_script(tmp.script("host_resets", "key SPACE\n"));
    SystemManager systems;
    register_all_handlers(systems);
    int score = 0;
    systems.register_update_system([&](float) {
      if (graphics::is_key_pressed(keys::SPACE))
        score++;
    });
    for (int i = 0; i < 60 && !runner.is_finished(); i++) {
      test_input::reset_frame();
      runner.tick(1.f / 60.f);
      systems.run(1.f / 60.f);
    }
    check(score == 1 && !runner.has_failed(),
          "a host-owned reset is not repeated by the runner");
  }

  // No manager renders at all: begin_render() is the boundary.
  {
    isolate();
    E2ERunner runner;
    runner.load_script(tmp.script("manual_render", "expect_text Hand drawn\n"));
    SystemManager systems;
    register_all_handlers(systems);
    for (int i = 0; i < 60 && !runner.is_finished(); i++) {
      runner.tick(1.f / 60.f);
      systems.run(1.f / 60.f);
      runner.begin_render();
      VisibleTextRegistry::instance().register_text("Hand drawn");
    }
    check(runner.is_finished() && !runner.has_failed(),
          "begin_render lets a manager-free render satisfy expect_text");
  }

  // E2EApp handlers in the caller's manager, where the caller put them.
  {
    isolate();
    std::string path = tmp.script("caller_manager", "stamp\n");
    char a0[] = "game", a1[] = "-f";
    char *argv[] = {a0, a1, path.data()};
    SystemManager systems;
    std::vector<std::string> order;
    systems.register_update_system([&](float) { order.push_back("before"); });
    auto app = E2EApp::create_in(systems, 3, argv, [&](SystemManager &sm) {
      register_command(sm, "stamp", [&](PendingE2ECommand &cmd) {
        order.push_back("handler");
        cmd.consume();
      });
    });
    systems.register_update_system([&](float) { order.push_back("after"); });
    check(app != nullptr && app->external_handlers,
          "create_in makes an app on the caller's manager");
    if (app) {
      app->tick(1.f / 60.f);
      check(order.empty(), "tick() alone does not run the caller's systems");
      systems.run(1.f / 60.f);
      check(order == std::vector<std::string>{"before", "handler", "after"},
            "the handler runs at the point the caller registered the app");
      for (int i = 0; i < 60 && !app->finished(); i++) {
        app->tick(1.f / 60.f);
        systems.run(1.f / 60.f);
      }
      check(app->finished() && app->finish() == 0,
            "the caller-manager run passes");
    }
  }
  {
    SystemManager systems;
    char a0[] = "game", a1[] = "-f", a2[] = "/nonexistent.e2e";
    char *argv[] = {a0, a1, a2};
    check(E2EApp::create_in(systems, 3, argv) == nullptr &&
              systems.update_systems_.empty(),
          "a missing script leaves the caller's manager untouched");
  }

  // Legacy spellings older games document.
  {
    char a0[] = "game", a1[] = "-f", a2[] = "boot.e2e";
    char *argv[] = {a0, a1, a2};
    check(should_run_e2e(3, argv), "-f starts e2e");
    const auto args = parse_e2e_args(3, argv);
    check(args.enabled && args.script_path == "boot.e2e" &&
              args.script_dir.empty(),
          "-f names the script file");
  }
  {
    char a0[] = "game", a1[] = "-d=scripts";
    char *argv[] = {a0, a1};
    check(should_run_e2e(2, argv), "-d starts e2e");
    const auto args = parse_e2e_args(2, argv);
    check(args.enabled && args.script_dir == "scripts" &&
              args.script_path.empty(),
          "-d= names the script directory");
  }

  EntityHelper::set_default_collection(nullptr);
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
