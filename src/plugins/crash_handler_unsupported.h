#pragma once

namespace afterhours {
namespace crash {
namespace detail {

inline constexpr int fatal_signals[] = {SIGSEGV, SIGABRT, SIGBUS, SIGILL,
                                        SIGFPE};

inline const char *platform_signal_name(int sig) {
  return sig == SIGBUS ? "SIGBUS (misaligned or unmapped access)" : nullptr;
}

inline void write_backtrace() {
  report_line("stack trace unavailable on this platform");
}

inline void write_backtrace_to(std::FILE *out) {
  warn_once(0, "@notimplemented crash::write_backtrace_to on this platform");
  (void)out;
}

} // namespace detail
} // namespace crash
} // namespace afterhours
