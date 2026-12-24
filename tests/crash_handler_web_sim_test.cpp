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
  const char *stack = "wasm callstack (simulated)";
  int n = 0;
  while (stack[n] && n + 1 < maxbytes) {
    out[n] = stack[n];
    ++n;
  }
  out[n] = '\0';
  return n;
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

  check(callstack_flags == (EM_LOG_C_STACK | EM_LOG_JS_STACK),
        "both stacks asked for, by the real flag values");
  check(callstack_maxbytes >= 1024, "into a buffer worth having");

  std::printf("%d/%d checks passed\n", checks_run - checks_failed, checks_run);
  return checks_failed == 0 ? 0 : 1;
}
