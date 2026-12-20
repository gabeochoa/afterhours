// A script with no UI behind it.
//
// This TU includes the runner-only entry and nothing else from the library:
// keys, waits, a custom command, visible-text assertions, and the animation
// knob all work, and the dependency file has no components, font, renderer,
// or UI umbrella in it. assert_no_overflow is the one built-in that walks a
// UI tree, so here it is unknown, which is the point.

#define AFTER_HOURS_USE_NONE 1
#define AFTER_HOURS_ENABLE_E2E_TESTING 1

#include <afterhours/src/plugins/e2e_testing/runner_only.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

using namespace afterhours;
using namespace afterhours::testing;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *expr, int line) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
  }
}
#define CHECK(expr) check((expr), #expr, __LINE__)

namespace {
struct Fixture {
  EntityCollection collection;
  SystemManager systems;
  E2ERunner runner;
  std::filesystem::path directory =
      std::filesystem::temp_directory_path() /
      ("afterhours-runner-only-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));

  Fixture() {
    EntityHelper::set_default_collection(&collection);
    reset_command_error_count();
    test_input::reset_all();
    std::filesystem::create_directory(directory);
  }

  ~Fixture() {
    test_input::reset_all();
    EntityHelper::set_default_collection(nullptr);
    std::filesystem::remove_all(directory);
  }

  void load(const std::string &text) {
    const auto path = directory / "script.e2e";
    std::ofstream(path) << text;
    runner.load_script(path.string());
  }

  void frames(int n) {
    const float dt = 1.f / 60.f;
    for (int i = 0; i < n && !runner.is_finished(); ++i) {
      // One render pass, as an app with its own drawing would report it.
      VisibleTextRegistry::instance().clear();
      VisibleTextRegistry::instance().register_text("hello from the game");
      runner.tick(dt);
      systems.run(dt);
      test_input::reset_frame();
    }
  }
};
} // namespace

int main() {
  {
    Fixture f;
    int served = 0;
    bool instant_during = false;
    register_script_handlers(f.systems);
    register_command<int>(f.systems, "serve_now",
                          [&](PendingE2ECommand &cmd, int count) {
                            served = count;
                            instant_during = motion::is_instant();
                            cmd.consume();
                          });
    register_unknown_handler(f.systems);
    register_cleanup(f.systems);

    f.load("disable_animations\n"
           "serve_now 3\n"
           "wait_frames 2\n"
           "expect_text hello\n"
           "expect_no_shader_failures\n"
           "enable_animations\n");
    f.frames(120);

    CHECK(f.runner.is_finished());
    CHECK(!f.runner.has_failed());
    CHECK(get_command_error_count() == 0);
    CHECK(served == 3);
    CHECK(instant_during);
    CHECK(!motion::is_instant());
  }

  {
    // The UI walk is not quietly registered anyway.
    Fixture f;
    register_all_script_handlers(f.systems);
    f.load("assert_no_overflow\n");
    f.frames(120);
    CHECK(f.runner.is_finished());
    CHECK(f.runner.has_failed());
  }

  std::printf("e2e_runner_only_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}
