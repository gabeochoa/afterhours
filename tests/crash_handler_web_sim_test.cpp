#include <cstdio>
#include <string>

#include <afterhours/src/crash_handler.h>

#ifdef AFTER_HOURS_HAS_EXECINFO
#error "web sim build must not take the execinfo path"
#endif

#ifndef AFTER_HOURS_HAS_EMSCRIPTEN_STACK
#error "web sim build must take the emscripten callstack path"
#endif

static int callstack_flags = 0;
static int callstack_maxbytes = 0;

extern "C" int emscripten_get_callstack(int flags, char *out, int maxbytes) {
  callstack_flags = flags;
  callstack_maxbytes = maxbytes;
  if (out == nullptr || maxbytes <= 0)
    return 0;
  const char *stack = "wasm callstack (simulated)";
  const int written =
      std::snprintf(out, static_cast<std::size_t>(maxbytes), "%s", stack);
  return written < maxbytes ? written : maxbytes - 1;
}

namespace {

std::string captured;

void capture(const char *, const char *message) { captured += message; }

int checks_run = 0;
int checks_failed = 0;

void check(bool ok, const char *what) {
  checks_run++;
  if (!ok) {
    checks_failed++;
    std::fprintf(stderr, "  FAIL: %s\n", what);
  }
}

} // namespace

int main() {
  using namespace afterhours::crash;

  install_handler();
  set_running_system("WebSimSystem");
  log_sink_fn = capture;
  detail::report("web sim crash");

  check(captured.find("afterhours crash: web sim crash") != std::string::npos,
        "the report names the crash");
  check(captured.find("WebSimSystem") != std::string::npos,
        "and names the system that was running");
  check(captured.find("wasm callstack (simulated)") != std::string::npos,
        "and reports the emscripten callstack");
  check((callstack_flags & EM_LOG_C_STACK) != 0 &&
            (callstack_flags & EM_LOG_JS_STACK) != 0,
        "asking for both the C and JS stacks");
  check(callstack_maxbytes >= 2048,
        "with a buffer a real callstack fits in");

  std::printf("%d/%d checks passed\n", checks_run - checks_failed, checks_run);
  return checks_failed == 0 ? 0 : 1;
}
