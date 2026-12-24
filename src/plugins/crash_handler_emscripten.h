#pragma once

#include <emscripten.h>

#define AFTER_HOURS_HAS_EMSCRIPTEN_STACK 1

namespace afterhours {
namespace crash {
namespace detail {

inline constexpr int fatal_signals[] = {SIGSEGV, SIGABRT, SIGBUS, SIGILL,
                                        SIGFPE};

inline const char *platform_signal_name(int sig) {
  return sig == SIGBUS ? "SIGBUS (misaligned or unmapped access)" : nullptr;
}

// Emscripten has no no-argument emscripten_get_callstack().
inline bool emscripten_stack(char *buffer, std::size_t size) {
  buffer[0] = '\0';
  const int written = emscripten_get_callstack(
      EM_LOG_C_STACK | EM_LOG_JS_STACK, buffer, static_cast<int>(size));
  if (written <= 0)
    return false;
  buffer[size - 1] = '\0';
  return buffer[0] != '\0';
}

inline void write_backtrace() {
  char stack[4096];
  if (emscripten_stack(stack, sizeof(stack)))
    report_line(stack);
  else
    report_line("stack trace unavailable (emscripten returned nothing)");
}

inline void write_backtrace_to(std::FILE *out) {
  char stack[4096];
  if (emscripten_stack(stack, sizeof(stack)))
    std::fprintf(out, "%s\n", stack);
}

} // namespace detail
} // namespace crash
} // namespace afterhours
