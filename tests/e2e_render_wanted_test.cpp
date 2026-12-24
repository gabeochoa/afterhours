#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/runner.h>

#include <chrono>
#include <fstream>
#include <thread>

using namespace afterhours;
using namespace afterhours::testing;

namespace {

struct Host {
  E2ERunner runner;
  SystemManager sm;
  std::filesystem::path path;
  std::string source = "stale";
  std::string texture = "stale";
  std::string captured;
  int frames = 0;
  int updates = 0;
  int renders = 0;
  int unread_pending = 0; // frames it told us to skip with work pending
  int eventually_frames = 0;
  int walking_frames = 0;

  explicit Host(std::string_view script) {
    static int serial = 0;
    path = std::filesystem::temp_directory_path() /
           ("afterhours-render-wanted-" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()) +
            "-" + std::to_string(serial++) + ".e2e");
    std::ofstream(path) << script;
    reset_command_error_count();
    auto &coll = EntityHelper::get_default_collection();
    coll.merge_entity_arrays();
    for (auto &e : coll.get_entities())
      if (e && e->has<PendingE2ECommand>()) e->cleanup = true;
    coll.cleanup();

    register_command(sm, "mark_new", [this](PendingE2ECommand &cmd) {
      source = "new";
      cmd.consume();
    });
    register_command(sm, "eventually", [this](PendingE2ECommand &cmd) {
      if (++eventually_frames >= 6)
        cmd.consume();
      else
        cmd.retry_with("not yet");
    });
    register_command(sm, "walk", [this](PendingE2ECommand &cmd) {
      cmd.start_running(10.f, [] {});
      cmd.report_progress("walking");
      if (++walking_frames >= 6) cmd.consume();
    });
    register_builtin_handlers(sm);
    sm.register_update_system(std::make_unique<HandleScreenshotCommand>(
        [this](const std::string &name) {
          captured = texture + ":" + name;
          return true;
        }));
    register_unknown_handler(sm);
    register_cleanup(sm);
    runner.set_timeout(60.f);
    runner.set_screenshot_callback([this](const std::string &name) {
      captured = texture + ":" + name;
      return true;
    });
    runner.load_script(path.string());
  }
  ~Host() {
    std::filesystem::remove(path);
    reset_command_error_count();
  }

  bool run(int max_frames = 2000, bool pace = false) {
    auto &coll = EntityHelper::get_default_collection();
    while (!runner.is_finished() && frames < max_frames) {
      ++frames;
      runner.tick(1.f / 60.f);
      const bool render = runner.will_read_render();
      if (!render &&
          (runner.pending_command_count() > 0 || runner.needs_render() ||
           runner.running_command()))
        ++unread_pending;
      coll.merge_entity_arrays();
      sm.tick(EntityHelper::get_entities_for_mod(), 1.f / 60.f);
      ++updates;
      coll.cleanup();
      if (render) {
        ++renders;
        VisibleTextRegistry::instance().clear();
        VisibleTextRegistry::instance().register_text(source);
        texture = source;
      }
      if (pace) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return runner.is_finished() && !runner.has_failed();
  }
  int skipped() const { return frames - renders; }
};

} // namespace

TEST(wait_frames_is_the_wait_scripts_actually_use) {
  ui_test::ImmTestHarness h;
  Host host("mark_new\nwait_frames 30\nscreenshot settled\n");
  CHECK(host.run());
  CHECK(host.skipped() >= 25);
  CHECK(host.updates == host.frames);
  CHECK(host.unread_pending == 0);
  CHECK(host.captured == "new:settled");
  CHECK(!host.runner.will_read_render()); // no script left
  CHECK(!host.runner.is_idle_waiting());
}

TEST(wait_seconds_and_settle_frames_skip_the_same_way) {
  ui_test::ImmTestHarness h;
  Host host("mark_new\nwait 0.5\nscreenshot settled\n");
  CHECK(host.run());
  CHECK(host.skipped() >= 20);
  CHECK(host.captured == "new:settled");
  CHECK(host.unread_pending == 0);

  Host slow("mark_new\nscreenshot settled\n");
  slow.runner.set_slow_mode(true, 0.5f);
  CHECK(slow.run());
  CHECK(slow.skipped() >= 20);
  CHECK(slow.captured == "new:settled");
}

TEST(pending_running_and_fresh_frames_always_render) {
  ui_test::ImmTestHarness h;
  Host host(
      "mark_new\n"
      "eventually\n"
      "walk\n"
      "wait_frames 20\n"
      "expect_text new\n"
      "screenshot_fresh freshy\n");
  CHECK(host.run());
  CHECK(host.eventually_frames == 6);
  CHECK(host.walking_frames == 6);
  CHECK(host.unread_pending == 0);
  CHECK(host.skipped() >= 15); // the wait, and only the wait
  CHECK(host.captured == "new:freshy");
}

TEST(a_wall_wait_renders_because_its_command_is_pending) {
  ui_test::ImmTestHarness h;
  Host host("wait_wall 0.05\nmark_new\nscreenshot settled\n");
  CHECK(host.run(2000, /*pace=*/true));
  CHECK(host.unread_pending == 0);
  CHECK(host.captured == "new:settled");
  E2ERunner empty;
  CHECK(!empty.will_read_render());
  CHECK(!empty.is_idle_waiting());
  Host fresh("wait_frames 5\n");
  CHECK(fresh.runner.will_read_render());
  CHECK(!fresh.runner.is_idle_waiting());
}

int main() { return ui_test::run_registered_tests("E2E render wanted"); }
