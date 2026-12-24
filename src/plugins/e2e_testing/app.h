#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../../drawing_helpers.h"
#include "../../graphics.h"
#include "../../random_engine.h"
#include "e2e_testing.h"
#include "harness.h"
#include "platform_test_input.h"
#include "runner.h"
#include "test_input.h"

namespace afterhours {
namespace testing {
struct E2EApp {
  E2EArgs args;
  E2ERunner runner;
  SystemManager handlers;
  std::string default_screenshot_dir;
  std::string pending_screenshot;
  // The request beside the name: whether the script wrote
  // screenshot_optional, and which script asked. Capture happens a
  // frame later in post_render, by which time the command is long
  // consumed, so this is the only place the answer can live.
  bool pending_screenshot_optional = false;
  std::size_t pending_screenshot_script = 0;
  // Every non-optional capture/write that failed, in order. The runner
  // is charged too; this is the host's own record and the backstop that
  // makes finish() non-zero even if a script was already closed.
  std::vector<std::string> screenshot_failures;
  std::function<const graphics::RenderTextureType *()> screenshot_source;
  // Capture seam. Empty means capture_render_texture_png; a host with
  // its own canvas (or a test that needs a write failure, which a real
  // GPU will not produce on request) can supply the bytes.
  std::function<std::optional<PNGCapture>(
      const graphics::RenderTextureType &)>
      screenshot_capture;
  int exit_code = 0;

  static std::unique_ptr<E2EApp>
  create(int argc, char *argv[],
         const std::function<void(SystemManager &)> &register_custom = {},
         const std::string &default_screenshot_dir = "") {
    if (!should_run_e2e(argc, argv))
      return nullptr;
    auto app = std::make_unique<E2EApp>();
    app->args = parse_e2e_args(argc, argv);
    app->default_screenshot_dir = default_screenshot_dir;
    platform_input::set_test_mode(true);
    configure_runner(app->runner, app->args);
    E2EApp *self = app.get();
    register_builtin_handlers(app->handlers);
    auto screenshots = std::make_unique<HandleScreenshotCommand>(
        [self](const std::string &name) {
          self->queue_screenshot(name, false);
          return true;
        });
    screenshots->on_optional([self](const std::string &name) {
      self->queue_screenshot(name, true);
      return true;
    });
    app->handlers.register_update_system(std::move(screenshots));
    app->handlers.register_update_system(
        std::make_unique<HandleResetTestStateCommand>(
            [self] {
              if (!self->pending_screenshot.empty()) {
                self->fail_screenshot(self->pending_screenshot,
                                      self->pending_screenshot_optional,
                                      self->pending_screenshot_script,
                                      "was dropped by reset_test_state");
                self->clear_pending_screenshot();
              }
            }));
    if (register_custom)
      register_custom(app->handlers);
    register_unknown_handler(app->handlers);
    register_cleanup(app->handlers);
    if (!app->args.script_dir.empty())
      app->runner.load_scripts_from_directory(app->args.script_dir);
    else if (!app->args.script_path.empty())
      app->runner.load_script(app->args.script_path);
    if (!app->runner.has_commands()) {
      log_error("e2e: no scripts found (dir '{}', file '{}')",
                app->args.script_dir, app->args.script_path);
      return nullptr;
    }
    return app;
  }

  static std::shared_ptr<E2EApp>
  attach(graphics::RunConfig &cfg, int argc, char *argv[],
         const std::function<void(SystemManager &)> &register_custom = {},
         const std::string &default_screenshot_dir = "") {
    if (!should_run_e2e(argc, argv))
      return nullptr;
    std::shared_ptr<E2EApp> app =
        create(argc, argv, register_custom, default_screenshot_dir);
    if (!app) {
      app = std::make_shared<E2EApp>();
      app->exit_code = 1;
      cfg.init = [init = cfg.init] {
        if (init)
          init();
        graphics::request_quit();
      };
      return app;
    }
    cfg.display = app->args.display_mode();
    if (cfg.fixed_dt <= 0.f)
      cfg.fixed_dt = 1.f / 60.f;
    cfg.frame = [app, frame = cfg.frame, dt = cfg.fixed_dt] {
      if (app->screenshot_source) {
        if (const auto *rt = app->screenshot_source())
          app->post_render(*rt);
      }
      if (app->finished()) {
        graphics::request_quit();
        return;
      }
      app->tick(dt);
      if (frame)
        frame();
    };
    cfg.cleanup = [app, cleanup = cfg.cleanup] {
      if (cleanup)
        cleanup();
      app->exit_code = app->finish();
    };
    return app;
  }

  void set_seed(std::uint32_t seed) {
    RandomEngine::get().set_seed(seed);
    runner.set_reset_callback([seed] { RandomEngine::get().set_seed(seed); });
  }

  void tick(float dt) {
    test_input::reset_frame();
    runner.tick(dt);
    EntityHelper::merge_entity_arrays();
    handlers.tick_all(EntityHelper::get_entities_for_mod(), dt);
  }

  void queue_screenshot(const std::string &name, bool optional) {
    // One pending capture is the design (post_render runs before the
    // next tick), so a second request arriving first means the host
    // ticked without rendering. Say which one was dropped instead of
    // overwriting it silently.
    if (!pending_screenshot.empty())
      fail_screenshot(pending_screenshot, pending_screenshot_optional,
                      pending_screenshot_script,
                      "was never captured before the next screenshot");
    pending_screenshot = name;
    pending_screenshot_optional = optional;
    pending_screenshot_script = runner.current_script_index();
  }

  void clear_pending_screenshot() {
    pending_screenshot.clear();
    pending_screenshot_optional = false;
  }

  void post_render(const graphics::RenderTextureType &target) {
    if (pending_screenshot.empty())
      return;
    const std::string name = pending_screenshot;
    const bool optional = pending_screenshot_optional;
    const std::size_t script = pending_screenshot_script;
    clear_pending_screenshot();
    const std::filesystem::path path =
        screenshot_path(args, name, default_screenshot_dir);
    std::error_code ec;
    if (path.has_parent_path())
      std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
      fail_screenshot(name, optional, script,
                      "cannot create " + path.parent_path().string() +
                          ": " + ec.message());
      return;
    }
    const auto png = screenshot_capture
                         ? screenshot_capture(target)
                         : capture_render_texture_png(target);
    if (!png || png->bytes.empty()) {
      fail_screenshot(name, optional, script, "failed to capture");
      return;
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
      fail_screenshot(name, optional, script,
                      "cannot open " + path.string() + " for writing");
      return;
    }
    out.write(reinterpret_cast<const char *>(png->bytes.data()),
              static_cast<std::streamsize>(png->bytes.size()));
    out.close();
    if (!out)
      fail_screenshot(name, optional, script,
                      "failed to write " + path.string());
  }

  bool finished() const { return runner.is_finished(); }

  int finish() {
    // A screenshot still pending here was never rendered: no
    // screenshot_source, or a host that stopped calling post_render.
    // That used to exit 0 with no file, which is the whole gap.
    if (!pending_screenshot.empty()) {
      fail_screenshot(pending_screenshot, pending_screenshot_optional,
                      pending_screenshot_script,
                      "was never captured (post_render did not run)");
      clear_pending_screenshot();
    }
    runner.print_results();
    return runner.is_finished() && !runner.has_failed() &&
                   screenshot_failures.empty()
               ? 0
               : 1;
  }

private:
  void fail_screenshot(const std::string &name, bool optional,
                       std::size_t script, const std::string &what) {
    const std::string message = "screenshot '" + name + "' " + what;
    if (optional) {
      log_info("e2e: optional {}", message);
      return;
    }
    screenshot_failures.push_back(message);
    runner.record_failure(message, script);
  }

};

} // namespace testing
} // namespace afterhours
