#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/app.h>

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

static int lambda_arg = 0;

struct MyCommand : System<PendingE2ECommand> {
  inline static int seen = 0;

  void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("my_cmd"))
      return;
    seen++;
    cmd.consume();
  }
};

// One script, driven to completion. Capture is the caller's move: most
// cases here are about what happens when it fails or never runs.
static std::unique_ptr<E2EApp> scripted_app(const std::filesystem::path &script,
                                            const std::string &text,
                                            const std::string &shots) {
  std::ofstream(script) << text;
  std::string path = script.string();
  char a0[] = "game", a1[] = "--test-script";
  char *argv[] = {a0, a1, path.data()};
  return E2EApp::create(3, argv, {}, shots);
}

static void run_to_end(E2EApp &app) {
  for (int i = 0; i < 200 && !app.finished(); i++)
    app.tick(1.f / 60.f);
}

int main() {
  printf("=== E2EApp ===\n\n");
  EntityCollection collection;
  EntityHelper::set_default_collection(&collection);
  {
    char a0[] = "game";
    char *argv[] = {a0};
    check(E2EApp::create(1, argv) == nullptr, "no --e2e, no app");
  }
  {
    char a0[] = "game", a1[] = "--test-script", a2[] = "/nonexistent.e2e";
    char *argv[] = {a0, a1, a2};
    check(E2EApp::create(3, argv) == nullptr,
          "--e2e with no scripts is nullptr, so the game can exit 1");
  }
  const auto script =
      std::filesystem::temp_directory_path() / "e2e_app_test.e2e";
  {
    std::ofstream(script) << "my_cmd\nlambda_cmd 7\nscreenshot shot_a\n";
    std::string path = script.string();
    char a0[] = "game", a1[] = "--test-script";
    char *argv[] = {a0, a1, path.data()};
    const std::uint32_t before = RandomEngine::get().get_seed();
    auto app = E2EApp::create(
        3, argv,
        [](SystemManager &sm) {
          sm.register_update_system(std::make_unique<MyCommand>());
          register_command(sm, "lambda_cmd", [](PendingE2ECommand &cmd) {
            lambda_arg = cmd.maybe_arg_as<int>(0).value_or(0);
            cmd.consume();
          });
        },
        (std::filesystem::temp_directory_path() / "e2e_app_shots").string());
    check(app != nullptr, "a script makes an app");
    check(app && app->default_screenshot_dir.ends_with("e2e_app_shots"),
          "default screenshot dir is kept");
    if (app)
      app->screenshot_capture =
          [](const graphics::RenderTextureType &) -> std::optional<PNGCapture> {
        return PNGCapture{{0x89, 'P', 'N', 'G'}};
      };
    check(app && RandomEngine::get().get_seed() == before,
          "create() leaves RandomEngine random");
    if (app)
      app->set_seed(42);
    check(RandomEngine::get().get_seed() == 42u, "set_seed() seeds it");
    bool queued = false;
    for (int i = 0; app && i < 20 && !app->finished(); i++) {
      app->tick(1.f / 60.f);
      queued = queued || app->pending_screenshot == "shot_a";
    }
    check(MyCommand::seen == 1, "custom handler consumed its command");
    check(lambda_arg == 7, "register_command lambda ran with its args");
    check(queued, "screenshot queues its name for post_render");
    check(app && app->finished(), "runner finishes");
    if (app)
      app->post_render(graphics::RenderTextureType{});
    check(std::filesystem::exists(std::filesystem::temp_directory_path() /
                                  "e2e_app_shots" / "shot_a.png"),
          "post_render writes the queued screenshot");
    check(app && app->finish() == 0, "a passing run exits 0");
  }
  {
    char a0[] = "game";
    char *argv[] = {a0};
    graphics::RunConfig cfg;
    bool ran = false;
    cfg.frame = [&] { ran = true; };
    check(E2EApp::attach(cfg, 1, argv) == nullptr && cfg.fixed_dt == 0.f,
          "attach without --e2e leaves cfg alone");
    cfg.frame();
    check(ran, "and keeps the game's frame");
  }
  {
    std::ofstream(script) << "wait_frames 2\n";
    std::string path = script.string();
    char a0[] = "game", a1[] = "--test-script";
    char *argv[] = {a0, a1, path.data()};
    graphics::RunConfig cfg;
    int game_frames = 0;
    cfg.frame = [&] { game_frames++; };
    auto app = E2EApp::attach(cfg, 3, argv);
    check(app != nullptr && cfg.fixed_dt > 0.f, "attach wraps an e2e run");
    for (int i = 0; app && i < 20 && !app->finished(); i++)
      cfg.frame();
    cfg.cleanup();
    check(game_frames > 0 && app && app->finished() && app->exit_code == 0,
          "wrapped frames run the game and the script to a passing exit");
  }
  // Pumpkin gap A: every way a deferred screenshot can not exist.
  {
    auto app = scripted_app(script, "screenshot gone\n", "shots");
    check(app != nullptr, "capture-failure script loads");
    if (app) {
      run_to_end(*app);
      app->post_render(graphics::RenderTextureType{}); // no texture, no PNG
      check(app->screenshot_failures.size() == 1,
            "a failed capture is recorded, not just logged");
      check(app->runner.has_failed(), "and charged to the runner");
      check(app->finish() == 1, "so the run exits non-zero");
    }
  }
  {
    auto app = scripted_app(script, "screenshot_optional gone\n", "shots");
    if (app) {
      run_to_end(*app);
      app->post_render(graphics::RenderTextureType{});
      check(app->screenshot_failures.empty() && app->finish() == 0,
            "screenshot_optional is the explicit way to allow it");
    }
  }
  {
    // Capture works, the directory is a regular file.
    const auto blocker =
        std::filesystem::temp_directory_path() / "e2e_app_blocker";
    std::ofstream(blocker) << "not a directory";
    auto app = scripted_app(script, "screenshot gone\n", blocker.string());
    if (app) {
      app->screenshot_capture =
          [](const graphics::RenderTextureType &) -> std::optional<PNGCapture> {
        return PNGCapture{{0x89, 'P', 'N', 'G'}};
      };
      run_to_end(*app);
      app->post_render(graphics::RenderTextureType{});
      check(app->screenshot_failures.size() == 1 && app->finish() == 1,
            "a failed write fails the script too");
    }
    std::filesystem::remove(blocker);
  }
  {
    auto app = scripted_app(script, "screenshot never\n", "shots");
    if (app) {
      run_to_end(*app);
      check(app->finish() == 1,
            "a screenshot post_render never ran for is not a pass");
    }
  }
  {
    auto app = scripted_app(script, "screenshot_optional never\n", "shots");
    if (app) {
      run_to_end(*app);
      check(app->finish() == 0, "unless the script said optional");
    }
  }
  {
    // Batch attribution: the capture fails after script A is finalized,
    // so it must amend A rather than charge B or nothing.
    const auto dir = std::filesystem::temp_directory_path() / "e2e_app_batch";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "a_shot.e2e") << "screenshot gone\n";
    std::ofstream(dir / "b_fine.e2e") << "wait_frames 1\n";
    std::string path = dir.string();
    char a0[] = "game", a1[] = "--test-script-dir";
    char *argv[] = {a0, a1, path.data()};
    auto app = E2EApp::create(3, argv, {}, "shots");
    check(app != nullptr, "batch loads");
    if (app) {
      run_to_end(*app);
      app->post_render(graphics::RenderTextureType{});
      const auto results = app->runner.results();
      check(results.size() == 2 && !results[0].passed && results[1].passed,
            "late capture failure lands on the script that asked");
      check(app->finish() == 1, "and the batch exits non-zero");
    }
    std::filesystem::remove_all(dir);
  }
  std::filesystem::remove(script);
  EntityHelper::set_default_collection(nullptr);
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
