// core_include_plugin_test.cpp
// Compile probe for the NEW include paths after the core trim (#464).
//
// Same consumer shape as core_include_shim_test.cpp -- ah.h first, then
// the headers it needs named directly -- but including the plugin paths
// (src/plugins/event_queue.h and src/plugins/crash_handler.h) instead of
// the old forwarding shims. Both probes must compile and pass on their
// own: the shims are a compatibility courtesy, not the only way in.

#include <afterhours/ah.h>

#include <afterhours/src/plugins/crash_handler.h>
#include <afterhours/src/plugins/event_queue.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const char *what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    std::fprintf(stderr, "  FAIL: %s\n", what);
  }
}

int main() {
  std::printf("=== core include plugins (new paths) ===\n\n");

  // EventQueue through the plugins/event_queue.h path.
  {
    afterhours::EventQueue<std::string, int> q;
    q.emit(2, "complete");
    q.emit(1, "effects");
    check(q.pending() == 2, "EventQueue counts pending via new plugin path");
    std::vector<std::string> out;
    q.drain([&](int, const std::string &e) { out.push_back(e); });
    check(out == std::vector<std::string>({"effects", "complete"}),
          "EventQueue drains in phase order via new plugin path");
  }

  // Crash handler through the plugins/crash_handler.h path.
  {
    afterhours::crash::install_handler();
    afterhours::crash::set_running_system("PluginProbeSystem");
    const char *running = afterhours::crash::running_system();
    check(running != nullptr &&
              std::strcmp(running, "PluginProbeSystem") == 0,
          "set_running_system is visible through crash::running_system()");
    check(afterhours::crash::detail::running_system() == running,
          "detail::running_system is the same slot SystemManager writes");
    afterhours::crash::set_running_system(nullptr);
    afterhours::crash::uninstall();
    check(afterhours::crash::running_system() == nullptr,
          "running_system stays cleared after uninstall");
  }

  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    std::printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  std::printf("All checks passed!\n");
  return 0;
}
