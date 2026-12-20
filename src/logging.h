
#pragma once

#include <cstdlib>

#include <cstdio>
#include <version> // __cpp_lib_format / __has_include, without pulling <format>

#include "monotonic_clock.h"

// Decide whether the full std::format-based logger is available/wanted.
//
// Lean logging (no-op log calls, skips the <format> include — the single
// heaviest include in the ECS core path, ~0.4s to parse per TU) kicks in when:
//   * AFTER_HOURS_LEAN_LOGGING is set explicitly (opt-in), OR
//   * <format> isn't actually available. std::format landed in libstdc++ 13 /
//     libc++ 17, so a C++20-capable-but-older toolchain (e.g. gcc 11/12, the
//     default on many machines) has no <format>. Rather than fail to compile,
//     fall back to no-op logging so afterhours builds out of the box. Log
//     output isn't part of the library's behavioral contract.
// Define AFTER_HOURS_REQUIRE_FORMAT to turn a missing <format> back into a hard
// error instead of silently going lean. The lite runtime profile is neither:
// it has a checked formatter of its own (format_text.h), so its log lines
// are the same lines, and <format> and <chrono> both stay out.
#ifndef AFTER_HOURS_HAS_FORMAT
#if defined(AFTER_HOURS_LITE_RUNTIME)
// Not even probed: clang writes a __has_include into the dependency file,
// and the lite audit reads that file.
#define AFTER_HOURS_HAS_FORMAT 0
#elif defined(__cpp_lib_format) && __has_include(<format>)
#define AFTER_HOURS_HAS_FORMAT 1
#else
#define AFTER_HOURS_HAS_FORMAT 0
#endif
#endif

#if !AFTER_HOURS_HAS_FORMAT && defined(AFTER_HOURS_REQUIRE_FORMAT) &&          \
    !defined(AFTER_HOURS_LITE_RUNTIME)
#error "afterhours: <format> not available (need libstdc++ 13+/libc++ 17+ or a newer compiler). Unset AFTER_HOURS_REQUIRE_FORMAT to fall back to no-op logging."
#endif

// Somewhere else for the log to go. log_file.h is the one in the box; a
// pointer, not an include, so a TU that does not want it pays nothing.
inline void (*log_sink_fn)(const char *level, const char *message) = nullptr;
// Raylib-style trace callback (level: 1 trace, 3 info, 4 warning, 5 error).
inline void (*trace_log_callback)(int level, const char *message) = nullptr;
inline void set_trace_log_callback(void (*callback)(int, const char *)) {
  trace_log_callback = callback;
}

namespace afterhours {

// Not LogLevel: nine games define a global one for their replaced
// logger, and their log macros expand inside namespace afterhours,
// where ours would hijack the name.
enum class LogSeverity {
  LOG_TRACE = 0,
  LOG_DEBUG = 1,
  LOG_INFO = 2,
  LOG_WARN = 3,
  LOG_ERROR = 4,
};

} // namespace afterhours

// The level argument to log_once_per, including for hosts that replace
// the logger. These are levels, not throttle keys.
enum {
  VENDOR_LOG_TRACE = 1,
  VENDOR_LOG_INFO = 2,
  VENDOR_LOG_WARN = 3,
  VENDOR_LOG_ERROR = 4
};

#if (defined(AFTER_HOURS_LEAN_LOGGING) ||                                      \
     (!AFTER_HOURS_HAS_FORMAT && !defined(AFTER_HOURS_LITE_RUNTIME))) &&       \
    !defined(AFTER_HOURS_REPLACE_LOGGING)

#include <string_view>

namespace afterhours {

inline void set_log_level(LogSeverity) {}

inline LogSeverity get_log_level() { return LogSeverity::LOG_INFO; }

inline void log_v(LogSeverity, std::string_view) {}

template <typename... Args>
inline void log_v(LogSeverity, const char *, Args &&...) {}

} // namespace afterhours

template <typename... Args> inline void log_trace(const char *, Args &&...) {}
template <typename... Args> inline void log_info(const char *, Args &&...) {}
template <typename... Args> inline void log_warn(const char *, Args &&...) {}
template <typename... Args> inline void log_error(const char *, Args &&...) {}
template <typename... Args> inline void log_clean(const char *, Args &&...) {}
template <typename Duration, typename... Args>
inline void log_once_per(Duration, int, const char *, Args &&...) {}

#elif !defined(AFTER_HOURS_REPLACE_LOGGING)

#include <atomic>
#include <cstdint>
#include <mutex>
#include <source_location>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>

#include "format_text.h"

// {} placeholders, checked at the call site in both profiles. Which
// formatter is behind them is format_text.h's business.

namespace afterhours {

inline std::atomic<LogSeverity> &min_log_level_storage() {
  static std::atomic<LogSeverity> level{LogSeverity::LOG_INFO};
  return level;
}

inline void set_log_level(LogSeverity level) {
  min_log_level_storage().store(level, std::memory_order_relaxed);
}

inline LogSeverity get_log_level() {
  return min_log_level_storage().load(std::memory_order_relaxed);
}

inline void log_v(LogSeverity level, std::string_view message) {
  if (level < get_log_level())
    return;
  const char *tag = "[INFO]";
  std::FILE *stream = stdout;
  switch (level) {
  case LogSeverity::LOG_TRACE:
    tag = "[TRACE]";
    break;
  case LogSeverity::LOG_DEBUG:
    tag = "[DEBUG]";
    break;
  case LogSeverity::LOG_INFO:
    tag = "[INFO]";
    break;
  case LogSeverity::LOG_WARN:
    tag = "[WARN]";
    break;
  case LogSeverity::LOG_ERROR:
    tag = "[ERROR]";
    stream = stderr;
    break;
  }
  const std::string text{message};
  static std::recursive_mutex mutex;
  std::lock_guard<std::recursive_mutex> lock(mutex);
  std::fprintf(stream, "%s %s\n", tag, text.c_str());
  if (log_sink_fn)
    log_sink_fn(tag, text.c_str());
}

template <typename... Args>
inline void log_v(LogSeverity level, afterhours::format_string<Args...> fmt,
                  Args &&...args) {
  if (level < get_log_level())
    return;
  const std::string message = format_text(fmt, std::forward<Args>(args)...);
  log_v(level, std::string_view{message});
}

} // namespace afterhours

template <typename... Args>
inline void log_trace(afterhours::format_string<Args...> fmt, Args &&...args) {
  afterhours::log_v(afterhours::LogSeverity::LOG_TRACE, fmt,
                    std::forward<Args>(args)...);
}

template <typename... Args>
inline void log_info(afterhours::format_string<Args...> fmt, Args &&...args) {
  afterhours::log_v(afterhours::LogSeverity::LOG_INFO, fmt,
                    std::forward<Args>(args)...);
}

template <typename... Args>
inline void log_warn(afterhours::format_string<Args...> fmt, Args &&...args) {
  afterhours::log_v(afterhours::LogSeverity::LOG_WARN, fmt,
                    std::forward<Args>(args)...);
}

template <typename... Args>
inline void log_error(afterhours::format_string<Args...> fmt, Args &&...args) {
  afterhours::log_v(afterhours::LogSeverity::LOG_ERROR, fmt,
                    std::forward<Args>(args)...);
}

template <typename... Args>
inline void log_clean(afterhours::format_string<Args...>, Args &&...) {
  // For now, clean logging is disabled
}

namespace afterhours::detail {

// A format string that also remembers where it was written, so
// log_once_per can throttle each call site on its own.
template <typename... Args> struct once_format_string {
  afterhours::format_string<Args...> fmt;
  std::source_location loc;
  template <typename T>
  consteval once_format_string(
      T &&s, std::source_location l = std::source_location::current())
      : fmt(std::forward<T>(s)), loc(l) {}
};

// A throttle interval is a std::chrono duration ordinarily and a time_span
// in a unit that may not include <chrono>. A chrono duration is read by its
// count and period rather than by naming the header, so both spellings work
// in both profiles and neither drags the chrono formatter in.
template <typename Duration> std::int64_t interval_ns(Duration interval) {
  if constexpr (std::is_same_v<Duration, afterhours::time_span>) {
    return interval.nanoseconds;
  } else {
    using Period = typename Duration::period;
    return static_cast<std::int64_t>(static_cast<long double>(interval.count()) *
                                     Period::num * 1000000000.0L /
                                     Period::den);
  }
}

} // namespace afterhours::detail

// The int is a VENDOR_LOG_* level. Throttling keys on the call site and
// the format text, so two warnings never share a window just because
// they share a level.
template <typename Duration, typename... Args>
inline void log_once_per(
    Duration interval, int vendor_level,
    afterhours::detail::once_format_string<std::type_identity_t<Args>...> fmt,
    Args &&...args) {
  using afterhours::LogSeverity;
  const LogSeverity level = vendor_level >= VENDOR_LOG_ERROR ? LogSeverity::LOG_ERROR
                         : vendor_level == VENDOR_LOG_WARN ? LogSeverity::LOG_WARN
                         : vendor_level == VENDOR_LOG_INFO ? LogSeverity::LOG_INFO
                                                           : LogSeverity::LOG_TRACE;
  if (level < afterhours::get_log_level())
    return;
  const std::string key = std::string(fmt.loc.file_name()) + ":" +
                          std::to_string(fmt.loc.line()) + ":" +
                          std::string(fmt.fmt.get());
  static std::unordered_map<std::string, std::int64_t> last;
  static std::mutex mutex;
  const std::int64_t now = afterhours::steady_now_ns();
  {
    std::lock_guard<std::mutex> lock(mutex);
    const auto it = last.find(key);
    if (it != last.end() &&
        now - it->second < afterhours::detail::interval_ns(interval))
      return;
    last[key] = now;
  }
  afterhours::log_v(level, fmt.fmt, std::forward<Args>(args)...);
}

#else

#include <string_view>

namespace afterhours {

inline void set_log_level(LogSeverity) {}

inline LogSeverity get_log_level() { return LogSeverity::LOG_INFO; }

inline void log_v(LogSeverity, std::string_view) {}

template <typename... Args>
inline void log_v(LogSeverity, const char *, Args &&...) {}

} // namespace afterhours

#endif

// A macro, so release does not evaluate the arguments -- sizeof doesn't
// evaluate its operand, and it keeps the compiler quiet about variables only
// used in a check.
#if !defined(AFTER_HOURS_REPLACE_VALIDATE)
#if defined(NDEBUG)
#define VALIDATE(condition, message)                                           \
  ((void)sizeof((condition)), (void)sizeof((message)))
#else
[[noreturn]] inline void validate_failed(const char *file, int line,
                                         const char *condition,
                                         const char *message) {
  log_error("VALIDATE({}) failed at {}:{}: {}", condition, file, line, message);
  std::abort();
}
#define VALIDATE(condition, message)                                           \
  ((condition) ? (void)0                                                       \
               : validate_failed(__FILE__, __LINE__, #condition, message))
#endif
#endif
