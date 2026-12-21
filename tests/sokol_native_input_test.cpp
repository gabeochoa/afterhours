// Gap #667: a native macOS input driver behind the harness.
//
// The windowed half has its own opt-in, AFTERHOURS_NATIVE_WINDOWED_TEST=1,
// rather than sharing AFTERHOURS_WINDOWED_TEST: this one takes the machine's
// real cursor, needs the Accessibility grant, and cannot run beside anything
// else that moves the pointer. It is a local gate, not a CI test, and it says
// which of those it is missing instead of failing downstream.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/file_drop.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/command_handlers.h>
#include <afterhours/src/plugins/e2e_testing/runner.h>

#if defined(__APPLE__) && defined(__OBJC__)
#import <AppKit/AppKit.h>
#endif
#include <chrono>
#include <deque>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#if defined(__APPLE__)
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

using namespace afterhours;
namespace g = afterhours::graphics;
namespace native = testing::native_input;

static int checks = 0;
static int failures = 0;
static void check(bool condition, const char *message) {
  ++checks;
  if (condition)
    return;
  ++failures;
  std::fprintf(stderr, "FAIL: %s\n", message);
}

static testing::PendingE2ECommand command(const char *name,
                                          std::vector<std::string> args = {}) {
  testing::PendingE2ECommand cmd;
  cmd.name = name;
  cmd.args = std::move(args);
  return cmd;
}

static void check_without_a_window() {
  testing::HandleNativeInputCommands handler;
  EntityCollection &coll = EntityHelper::get_default_collection();
  const auto run = [&](testing::PendingE2ECommand cmd) {
    handler.for_each_with(coll.createEntity(), cmd, 0.f);
    return cmd;
  };

  auto press = run(command("native_press", {"10", "10"}));
  check(!press.succeeded() &&
            press.error_message.find("native_mode on") != std::string::npos,
        "a real drag without native mode refuses, by name");
  auto mode = run(command("native_mode", {"on"}));
  check(!mode.succeeded() &&
            mode.error_message.find("real window") != std::string::npos,
        "and native mode without a window says so rather than posting "
        "input at a headless run");
  check(!run(command("native_mode", {"sideways"})).succeeded(),
        "a mode nobody has fails");

  // The cursor lock, held by somebody else.
#if defined(__APPLE__)
  const int other = ::open("/tmp/afterhours-native-cursor.lock", O_CREAT | O_RDWR, 0644);
  check(other >= 0 && ::flock(other, LOCK_EX | LOCK_NB) == 0,
        "another gate can hold the cursor");
  const auto busy = native::acquire_cursor();
  check(busy && busy->find("one pointer") != std::string::npos,
        "and this one is told the machine is busy, not left to fight it");
  ::flock(other, LOCK_UN);
  ::close(other);
  check(!native::acquire_cursor(), "then it can have it");
  check(!native::acquire_cursor(), "and having it twice is having it");
  native::release_cursor();
#endif

  // Cadence: the favour, and the switch that takes it away.
  unsetenv("AFTERHOURS_E2E_REAL_CADENCE");
  check(native::wants_full_cadence(true), "a script is lent full cadence");
  check(!native::wants_full_cadence(false), "an idle app is not");
  setenv("AFTERHOURS_E2E_REAL_CADENCE", "1", 1);
  check(native::real_cadence() && !native::wants_full_cadence(true),
        "real cadence leaves the policy alone");
  setenv("AFTERHOURS_E2E_REAL_CADENCE", "0", 1);
  check(!native::real_cadence(), "and 0 is not on");
  unsetenv("AFTERHOURS_E2E_REAL_CADENCE");

  testing::E2ERunner runner;
  check(!runner.wants_full_cadence(),
        "a runner with no script wants no frames");

  char *plain[] = {(char *)"app", nullptr};
  check(!native::maybe_run_drag_source(1, plain),
        "an ordinary launch is not a drag source");
}

static void check_windowed(const std::filesystem::path &file) {
  testing::HandleNativeInputCommands handler;
  EntityCollection &coll = EntityHelper::get_default_collection();
  std::deque<testing::PendingE2ECommand> script;
  script.push_back(command("native_mode", {"on"}));
  script.push_back(command("native_press", {"100", "80"}));
  script.push_back(command("native_drag_to", {"300", "200", "12"}));
  script.push_back(command("native_release"));
  script.push_back(
      command("native_file_drag", {"80", "80", "350", "230", file.string()}));
  script.push_back(command("native_restore_cursor"));
  script.push_back(command("native_mode", {"off"}));

  std::size_t at = 0;
  int frames = 0;
  bool saw_down = false;
  std::pair<float, float> down_at{0, 0};
  std::string failed;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(40);

  g::RunConfig cfg;
  cfg.width = 480;
  cfg.height = 320;
  cfg.title = "afterhours native input test";
  cfg.target_fps = 60;
  cfg.enable_file_drop = true;
  cfg.frame = [&] {
    ++frames;
    auto &input = g::metal_detail::input_state();
    if (input.mouse_down[0] && !saw_down) {
      saw_down = true;
      const auto pos = g::MetalPlatformAPI::get_mouse_position();
      down_at = {pos.x, pos.y};
    }
    if (frames == 3) {
      // Somewhere named, not wherever sokol centred it: on a shared
      // machine the centre of the screen is under somebody else's window,
      // and AppKit quite correctly gives the drop to them.
      NSWindow *w = (__bridge NSWindow *)sapp_macos_get_window();
      const NSRect visible = [[NSScreen mainScreen] visibleFrame];
      [w setFrame:NSMakeRect(visible.origin.x + 60,
                             NSMaxY(visible) - 420, 480, 352)
          display:YES];
      [NSApp activateIgnoringOtherApps:YES];
      [w makeKeyAndOrderFront:nil];
    }
    if (frames == 5) {
      NSWindow *w = (__bridge NSWindow *)sapp_macos_get_window();
      std::printf("destination content=%s registered=%s window_registered=%s level=%ld key=%d\n",
                  [[w contentView].className UTF8String],
                  [[[w contentView] registeredDraggedTypes] componentsJoinedByString:@","].UTF8String,
                  [[(id)w registeredDraggedTypes] componentsJoinedByString:@","].UTF8String,
                  (long)w.level, (int)([NSApp keyWindow] == w));
      std::printf("window frame %.0f,%.0f %.0fx%.0f content %.0fx%.0f\n", w.frame.origin.x,w.frame.origin.y,w.frame.size.width,w.frame.size.height,[[w contentView] frame].size.width,[[w contentView] frame].size.height);
    }
    if (at < script.size() && frames > 5) {
      auto &cmd = script[at];
      handler.for_each_with(coll.createEntity(), cmd, 1.f / 60.f);
      if (cmd.is_consumed()) {
        if (!cmd.succeeded() && failed.empty())
          failed = cmd.name + ": " + cmd.error_message;
        ++at;
      } else {
        cmd.frames_alive++;
      }
    }
    g::begin_drawing();
    g::clear_background(ColorType{40, 100, 70, 255});
    g::end_drawing();
    if (at >= script.size() || !failed.empty() ||
        std::chrono::steady_clock::now() > deadline) {
      // sapp_run never returns on macOS, so the verdict is reached here,
      // and the cursor is given back whatever happened.
      native::release_cursor();
      const auto dropped = file_drop::peek_dropped_files();
      std::printf("windowed native: commands=%zu/%zu down=%d at %.0f,%.0f "
                  "dropped=%zu %s\n",
                  at, script.size(), saw_down ? 1 : 0, down_at.first,
                  down_at.second, dropped.size(), failed.c_str());
      if (!native::can_post()) {
        // The local gate's requirement, not a defect: say it and stop.
        std::printf("no Accessibility grant on this machine, so the drag "
                    "itself was not run\n");
        check(failed.find("Accessibility") != std::string::npos,
              "and the command said so before moving anything");
      } else {
        check(failed.empty(), "every native command succeeded");
        check(saw_down, "the window server's cursor pressed this window");
        check(std::abs(down_at.first - 100) < 6 &&
                  std::abs(down_at.second - 80) < 6,
              "where the script said, in content space");
        check(dropped.size() == 1 &&
                  dropped[0].find(file.filename().string()) !=
                      std::string::npos,
              "and AppKit delivered a file dragged from another process");
      }
      std::printf("%d/%d checks passed\n", checks - failures, checks);
      std::fflush(stdout);
      if (failures)
        std::_Exit(1);
      g::request_quit();
    }
  };
  g::run(cfg);
}

int main(int argc, char *argv[]) {
  if (auto source = native::maybe_run_drag_source(argc, argv))
    return *source;
  check_without_a_window();
  const char *windowed = std::getenv("AFTERHOURS_NATIVE_WINDOWED_TEST");
  if (windowed && std::strcmp(windowed, "1") == 0) {
    const auto file = std::filesystem::temp_directory_path() /
                      "afterhours-native-drop.txt";
    std::ofstream(file) << "dragged in from another process\n";
    check_windowed(file);
  } else {
    std::printf("native windowed half skipped: set "
                "AFTERHOURS_NATIVE_WINDOWED_TEST=1 on a machine that grants "
                "Accessibility and is not being used\n");
  }
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
