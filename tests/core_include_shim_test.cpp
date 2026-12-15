// core_include_shim_test.cpp
// Compile probe for the OLD include paths after the core trim (#464).
//
// ah.h no longer transitively provides EventQueue or the crash handler:
// src/ecs.h dropped core/event_queue.h and src/core/system.h dropped
// crash_handler.h. A consumer that only included <afterhours/ah.h> and
// used either one must now include it directly. This TU is that consumer,
// using the old forwarding shims (src/crash_handler.h and
// src/core/event_queue.h); the compile is the point, the checks below
// only prove the symbols the shims forward are the live ones -- notably
// that crash::set_running_system (now in core/system_timing.h, reached
// through system.h) and the running_system the crash report reads are
// the same slot.

#include <afterhours/ah.h>

#include <afterhours/src/core/event_queue.h>
#include <afterhours/src/crash_handler.h>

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
  std::printf("=== core include shims (old paths) ===\n\n");

  // EventQueue through the core/event_queue.h shim.
  {
    afterhours::EventQueue<std::string, int> q;
    q.emit(2, "complete");
    q.emit(1, "effects");
    std::vector<std::string> out;
    q.drain([&](int, const std::string &e) { out.push_back(e); });
    check(out == std::vector<std::string>({"effects", "complete"}),
          "EventQueue drains in phase order via old shim path");
    check(q.empty(), "EventQueue is empty after drain via old shim path");
  }

  // Crash handler through the src/crash_handler.h shim. install/uninstall
  // round-trip without crashing: the point is that install_handler is
  // declared and linkable from this include alone.
  {
    afterhours::crash::install_handler();
    afterhours::crash::set_running_system("ShimProbeSystem");
    const char *running = afterhours::crash::running_system();
    check(running != nullptr && std::strcmp(running, "ShimProbeSystem") == 0,
          "set_running_system is visible through crash::running_system()");
    check(afterhours::crash::detail::running_system() == running,
          "detail::running_system is the same slot SystemManager writes");
    afterhours::crash::set_running_system(nullptr);
    check(afterhours::crash::running_system() == nullptr,
          "running_system clears back to nullptr");
    afterhours::crash::uninstall();
  }

  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    std::printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  std::printf("All checks passed!\n");
  return 0;
}
