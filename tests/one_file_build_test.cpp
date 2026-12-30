// src/afterhours.mm is the only library file this links, and the Makefile passes
// no -framework and no -lobjc. If the file loses a plugin's compiled half or a
// framework, this stops linking or a class below goes missing.
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/file_watcher.h>
#include <afterhours/src/plugins/files.h>
#include <afterhours/src/plugins/json.h>
#include <afterhours/src/plugins/native_dialogs.h>

#include <objc/runtime.h>

#include <cstdio>
#include <variant>

namespace g = afterhours::graphics;

static int failures = 0;

static void check(bool ok, const char *what) {
  std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
  failures += !ok;
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 48;
  const bool started = g::init(cfg);
  check(started, "the backend starts without a window");
  if (started) {
    g::begin_frame();
    afterhours::draw_rectangle({4, 4, 8, 8}, afterhours::Color{255, 0, 0, 255});
    g::end_frame();
    g::shutdown();
  }

  const afterhours::files::TestRoots roots;
  afterhours::files::init("one_file_build", "resources");
  check(!afterhours::files::get_save_path().empty(), "files has a save path");

  const auto json = afterhours::Json::parse(R"({"lives": 3})");
  check(json["lives"].get<int>() == 3, "json parses");

  afterhours::file_watcher::Watcher watcher;
  check(std::holds_alternative<afterhours::file_watcher::Started>(
            watcher.start({roots.root})),
        "the file watcher starts");

  check(static_cast<bool>(afterhours::native_dialogs::native_async_backend()),
        "native dialogs have a backend");
  check(objc_getClass("NSWorkspace") != nullptr,
        "AppKit is loaded for reduced_motion.h");
  check(objc_getClass("NSUserDefaults") != nullptr,
        "Foundation is loaded for appearance.h");
  return failures;
}
