#pragma once

#include <execinfo.h>

#define AFTER_HOURS_HAS_EXECINFO 1

namespace afterhours {
namespace crash {
namespace detail {

inline constexpr int fatal_signals[] = {SIGSEGV, SIGABRT, SIGBUS, SIGILL,
                                        SIGFPE};

inline const char *platform_signal_name(int sig) {
  return sig == SIGBUS ? "SIGBUS (misaligned or unmapped access)" : nullptr;
}

inline void write_backtrace() {
  void *frames[64];
  const int count = backtrace(frames, 64);
  char **symbols = backtrace_symbols(frames, count);
  if (symbols == nullptr)
    return;
  // Skip the handler's own frames.
  for (int i = 2; i < count; i++) {
    char index[16];
    std::snprintf(index, sizeof(index), "  #%-2d ", i - 2);
    report_line(std::string(index) + symbols[i]);
  }
  std::free(symbols);
}

inline void write_backtrace_to(std::FILE *out) {
  void *frames[64];
  const int count = backtrace(frames, 64);
  char **symbols = backtrace_symbols(frames, count);
  if (symbols == nullptr)
    return;
  for (int i = 2; i < count; i++)
    std::fprintf(out, "  #%-2d %s\n", i - 2, symbols[i]);
  std::free(symbols);
}

} // namespace detail
} // namespace crash
} // namespace afterhours
