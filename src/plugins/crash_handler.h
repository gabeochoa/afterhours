#pragma once

// Turn a crash into a report.
//
// The library is where the aborts come from -- a missing singleton, an empty
// gen_first_enforce, every VALIDATE -- so the handler belongs here too.
//
// Reports to stderr and log_sink_fn, so log_file.h picks it up. Not through
// log_error: a host that replaced logging with one that aborts would re-enter
// the handler from inside the report.

#include <cstddef>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

#include "../core/system_timing.h"
#include "../logging.h"
#include "../warn_once.h"

// execinfo.h/backtrace() only exist where the platform ships them. Web
// (Emscripten) builds are clang and non-Windows, so they hit the old include
// and have neither header nor functions; wordproc needed a web-only compat
// shim that upstreamed this. Probe the header instead of the compiler.
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__) && __has_include(<execinfo.h>)
#define AFTER_HOURS_HAS_EXECINFO 1
#include <execinfo.h>
#endif

#if defined(__EMSCRIPTEN__) && __has_include(<emscripten.h>)
// Emscripten has no execinfo; it reports its own callstack instead.
#include <emscripten.h>
#define AFTER_HOURS_HAS_EMSCRIPTEN_STACK 1
#endif

namespace afterhours {
namespace crash {

namespace detail {

inline void report_line(const std::string &message) {
  std::fprintf(stderr, "[ERROR] %s\n", message.c_str());
  if (log_sink_fn)
    log_sink_fn("[ERROR]", message.c_str());
}

inline volatile std::sig_atomic_t &reporting() {
  static volatile std::sig_atomic_t active = 0;
  return active;
}

inline void write_backtrace() {
#ifdef AFTER_HOURS_HAS_EXECINFO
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
#elif defined(AFTER_HOURS_HAS_EMSCRIPTEN_STACK)
  if (const char *stack = emscripten_get_callstack())
    report_line(stack);
#else
  report_line("stack trace unavailable on this platform");
#endif
}

inline void write_backtrace_to(std::FILE *out) {
#ifdef AFTER_HOURS_HAS_EXECINFO
  void *frames[64];
  const int count = backtrace(frames, 64);
  char **symbols = backtrace_symbols(frames, count);
  if (symbols == nullptr)
    return;
  for (int i = 2; i < count; i++)
    std::fprintf(out, "  #%-2d %s\n", i - 2, symbols[i]);
  std::free(symbols);
#elif defined(AFTER_HOURS_HAS_EMSCRIPTEN_STACK)
  if (const char *stack = emscripten_get_callstack())
    std::fprintf(out, "%s\n", stack);
#else
  warn_once(0, "@notimplemented crash::write_backtrace_to on this platform");
  (void)out;
#endif
}

inline constexpr std::size_t tail_line_count = 48;
inline constexpr std::size_t tail_line_length = 256;

inline char (&tail_lines())[tail_line_count][tail_line_length] {
  static char lines[tail_line_count][tail_line_length] = {};
  return lines;
}

inline volatile std::sig_atomic_t &tail_written() {
  static volatile std::sig_atomic_t count = 0;
  return count;
}

inline void tail_append(const char *level, const char *message) {
  char *slot = tail_lines()[tail_written() % tail_line_count];
  std::size_t n = 0;
  for (const char *p = level; *p && n + 1 < tail_line_length; p++)
    slot[n++] = *p;
  if (n + 1 < tail_line_length)
    slot[n++] = ' ';
  for (const char *p = message; *p && n + 1 < tail_line_length; p++)
    slot[n++] = (*p == '\n' || *p == '\r') ? ' ' : *p;
  slot[n] = '\0';
  tail_written() = tail_written() + 1;
}

inline void (*&previous_sink())(const char *, const char *) {
  static void (*sink)(const char *, const char *) = nullptr;
  return sink;
}

inline void tail_sink(const char *level, const char *message) {
  tail_append(level, message);
  if (previous_sink())
    previous_sink()(level, message);
}

inline bool &sink_chained() {
  static bool chained = false;
  return chained;
}

inline constexpr std::size_t report_path_length = 1024;

inline char *report_path_buffer() {
  static char path[report_path_length] = {};
  return path;
}

inline bool &installed() {
  static bool on = false;
  return on;
}

inline std::terminate_handler &previous_terminate() {
  static std::terminate_handler handler = nullptr;
  return handler;
}

inline constexpr int fatal_signals[] = {SIGSEGV, SIGABRT,
#ifdef SIGBUS
                                        SIGBUS,
#endif
                                        SIGILL, SIGFPE};

inline constexpr std::size_t context_entry_count = 16;
inline constexpr std::size_t context_key_length = 48;
inline constexpr std::size_t context_value_length = 512;

struct ContextEntry {
  char key[context_key_length] = {};
  char value[context_value_length] = {};
};

inline ContextEntry (&context_entries())[context_entry_count] {
  static ContextEntry entries[context_entry_count] = {};
  return entries;
}

inline volatile std::sig_atomic_t &context_updating() {
  static volatile std::sig_atomic_t updating = 0;
  return updating;
}

inline void copy_truncated(char *out, std::size_t capacity, const char *text) {
  const std::size_t length = std::strlen(text);
  if (length < capacity) {
    std::memcpy(out, text, length + 1);
    return;
  }
  std::memcpy(out, text, capacity - 4);
  std::memcpy(out + capacity - 4, "...", 4);
}

inline void write_context(std::FILE *out) {
  if (entity_count() >= 0)
    std::fprintf(out, "entities: %d\n", entity_count());
  if (context_updating()) {
    std::fprintf(out, "context: being updated when it crashed\n");
    return;
  }
  bool any = false;
  for (const auto &entry : context_entries()) {
    if (entry.key[0] == '\0')
      continue;
    if (!any)
      std::fprintf(out, "context:\n");
    any = true;
    std::fprintf(out, "  %s: %s\n", entry.key, entry.value);
  }
}

inline bool write_report_file(const char *what) {
  if (report_path_buffer()[0] == '\0')
    return false;
  std::FILE *out = std::fopen(report_path_buffer(), "w");
  if (out == nullptr)
    return false;
  std::fprintf(out, "---- afterhours crash: %s ----\n", what);
  if (running_system() != nullptr)
    std::fprintf(out, "while running system: %s\n", running_system());
  else
    std::fprintf(out, "not inside a system\n");
  write_context(out);
  std::fprintf(out, "backtrace:\n");
  write_backtrace_to(out);
  const std::size_t written = static_cast<std::size_t>(tail_written());
  const std::size_t count =
      written < tail_line_count ? written : tail_line_count;
  std::fprintf(out, "recent log (last %zu lines):\n", count);
  for (std::size_t i = written - count; i < written; i++)
    std::fprintf(out, "%s\n", tail_lines()[i % tail_line_count]);
  std::fclose(out);
  return true;
}

inline void report(const char *what) {
  if (reporting())
    return;
  reporting() = 1;
  write_report_file(what);
  report_line(std::string("---- afterhours crash: ") + what + " ----");
  if (running_system() != nullptr)
    report_line(std::string("while running system: ") + running_system());
  else
    report_line("not inside a system");
  if (entity_count() >= 0)
    report_line("entities: " + std::to_string(entity_count()));
  if (!context_updating())
    for (const auto &entry : context_entries())
      if (entry.key[0] != '\0')
        report_line(std::string("  ") + entry.key + ": " + entry.value);
  // No flush needed, the sink writes a line at a time.
  write_backtrace();
}

inline void on_signal(int sig) {
  const char *name = "signal";
  switch (sig) {
  case SIGSEGV:
    name = "SIGSEGV (bad memory access)";
    break;
  case SIGABRT:
    name = "SIGABRT (abort, usually a failed invariant)";
    break;
#ifdef SIGBUS
  case SIGBUS:
    name = "SIGBUS (misaligned or unmapped access)";
    break;
#endif
  case SIGILL:
    name = "SIGILL (illegal instruction)";
    break;
  case SIGFPE:
    name = "SIGFPE (arithmetic error)";
    break;
  default:
    break;
  }
  report(name);
  // Re-raise so the exit status and any debugger still see a crash.
  std::signal(sig, SIG_DFL);
  std::raise(sig);
}

inline void on_terminate() {
  report("std::terminate (uncaught exception)");
  std::abort();
}

} // namespace detail

// What only the game knows -- the level, the document, the graph -- kept
// where a signal handler can read it. This is deliberately not the callback
// the gap asked for: a std::function running inside SIGSEGV, allocating a
// string describing a heap that may be the thing that broke, is how a crash
// report becomes a second crash. Call this when the value changes (a level
// load, not a frame); it copies into fixed buffers, updates in place by key,
// truncates visibly, and answers false when the table is full. Main thread.
inline bool set_context(const char *key, const char *value) {
  if (key == nullptr || key[0] == '\0' || value == nullptr)
    return false;
  detail::context_updating() = 1;
  detail::ContextEntry *slot = nullptr;
  for (auto &entry : detail::context_entries()) {
    if (std::strncmp(entry.key, key, detail::context_key_length) == 0) {
      slot = &entry;
      break;
    }
    if (slot == nullptr && entry.key[0] == '\0')
      slot = &entry;
  }
  if (slot == nullptr) {
    detail::context_updating() = 0;
    return false;
  }
  detail::copy_truncated(slot->key, detail::context_key_length, key);
  detail::copy_truncated(slot->value, detail::context_value_length, value);
  detail::context_updating() = 0;
  return true;
}

inline void clear_context() {
  detail::context_updating() = 1;
  for (auto &entry : detail::context_entries())
    entry = detail::ContextEntry{};
  detail::context_updating() = 0;
}

// Call once at startup. Fine before the log file exists; it buffers.
inline void install_handler() {
  if (detail::installed())
    return;
  detail::installed() = true;
  for (int sig : detail::fatal_signals)
    std::signal(sig, detail::on_signal);
  detail::previous_terminate() = std::set_terminate(detail::on_terminate);
}

inline void install(const char *report_path) {
  if (report_path != nullptr && report_path[0] != '\0') {
    std::strncpy(detail::report_path_buffer(), report_path,
                 detail::report_path_length - 1);
    detail::report_path_buffer()[detail::report_path_length - 1] = '\0';
  }
  if (!detail::sink_chained()) {
    detail::previous_sink() = log_sink_fn;
    log_sink_fn = detail::tail_sink;
    detail::sink_chained() = true;
  }
  install_handler();
}

inline void uninstall() {
  for (int sig : detail::fatal_signals)
    std::signal(sig, SIG_DFL);
  if (detail::previous_terminate() != nullptr)
    std::set_terminate(detail::previous_terminate());
  if (detail::sink_chained() && log_sink_fn == detail::tail_sink)
    log_sink_fn = detail::previous_sink();
  detail::previous_sink() = nullptr;
  detail::sink_chained() = false;
  detail::report_path_buffer()[0] = '\0';
  clear_context();
  detail::installed() = false;
}

} // namespace crash
} // namespace afterhours
