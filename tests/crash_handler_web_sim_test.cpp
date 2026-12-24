#include <cstdio>
#include <cstring>
#include <string>

#include <afterhours/src/crash_handler.h>

#ifdef AFTER_HOURS_HAS_EXECINFO
#error "web sim build must not take the execinfo path"
#endif

#ifndef AFTER_HOURS_HAS_EMSCRIPTEN_STACK
#error "web sim build must take the emscripten callstack path"
#endif

namespace {
int callstack_calls = 0;
int callstack_flags = 0;
int callstack_maxbytes = 0;
bool callstack_out_was_null = false;
} // namespace

// Same contract as the real function: write a NUL-terminated callstack into
// the caller's buffer, never past maxbytes, and return how much was written.
extern "C" int emscripten_get_callstack(int flags, char *out, int maxbytes) {
  callstack_calls++;
  callstack_flags = flags;
  callstack_maxbytes = maxbytes;
  callstack_out_was_null = out == nullptr;
  if (out == nullptr || maxbytes <= 0)
    return 0;
  const char stack[] = "wasm callstack (simulated)";
  std::strncpy(out, stack, static_cast<std::size_t>(maxbytes) - 1);
  out[maxbytes - 1] = '\0';
  return static_cast<int>(std::strlen(out));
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

  // The report-file path is the second call site; exercise it directly so
  // a fix to only one of the two cannot pass. tmpfile() keeps this off disk.
  const int calls_before = callstack_calls;
  std::FILE *out = std::tmpfile();
  check(out != nullptr, "tmpfile for the report-file path");
  if (out != nullptr) {
    detail::write_backtrace_to(out);
    std::rewind(out);
    char buffer[256] = {};
    const std::size_t read = std::fread(buffer, 1, sizeof(buffer) - 1, out);
    std::fclose(out);
    check(read > 0 && std::string(buffer).find("wasm callstack (simulated)") !=
                          std::string::npos,
          "the report-file path writes the emscripten callstack too");
  }
  check(callstack_calls == calls_before + 1,
        "each backtrace path asks emscripten exactly once");
  check((callstack_flags & EM_LOG_C_STACK) != 0,
        "the call asks for the C stack (EM_LOG_C_STACK)");
  check(!callstack_out_was_null && callstack_maxbytes >= 1024,
        "and hands over a real buffer, not a token one");
  std::printf("callstack: calls=%d flags=%d maxbytes=%d\n", callstack_calls,
              callstack_flags, callstack_maxbytes);

  std::printf("%d/%d checks passed\n", checks_run - checks_failed, checks_run);
  return checks_failed == 0 ? 0 : 1;
}
