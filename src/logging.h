
#pragma once

#include <cstdlib>

#include <cstdio>
#include <version> // __cpp_lib_format / __has_include, without pulling <format>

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
// error instead of silently going lean.
#if defined(__cpp_lib_format) && __has_include(<format>)
#define AFTER_HOURS_HAS_FORMAT 1
#else
#define AFTER_HOURS_HAS_FORMAT 0
#endif

#if !AFTER_HOURS_HAS_FORMAT && defined(AFTER_HOURS_REQUIRE_FORMAT)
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

#if (defined(AFTER_HOURS_LEAN_LOGGING) || !AFTER_HOURS_HAS_FORMAT) &&           \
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
#include <chrono>
#include <format>
#include <source_location>
#include <string_view>
#include <type_traits>

// C++20 format-based logging with {} placeholders.
//
// The templates here do the part that has to happen at the call site:
// compile-time format checking, the level test, and building the format
// arguments. Formatting, the stream, the sink, and the throttle map are
// behind type-erased functions, so a TU's log calls do not each instantiate
// std::format's core and log_once_per does not get a map per argument pack.
//
// Those functions are inline by default, so header-only keeps working with
// nothing to link. Define AFTER_HOURS_COMPILED_LOGGING for the whole target
// and compile src/logging.cpp once to move them out of every other TU
// instead. The define belongs on the command line, not in a source file:
// a TU that sees it and a TU that does not disagree about whether these
// functions are inline. <format> stays either way, because the call site
// checking is the point of the API; AFTER_HOURS_LEAN_LOGGING is still the
// way to give that up.
#if defined(AFTER_HOURS_LOGGING_IMPLEMENTATION)
#define AFTER_HOURS_LOG_DEF
#define AFTER_HOURS_LOG_BODIES 1
#elif defined(AFTER_HOURS_COMPILED_LOGGING)
#define AFTER_HOURS_LOG_DEF
#define AFTER_HOURS_LOG_BODIES 0
#else
#define AFTER_HOURS_LOG_DEF inline
#define AFTER_HOURS_LOG_BODIES 1
#endif

#if AFTER_HOURS_LOG_BODIES
#include <mutex>
#include <string>
#include <unordered_map>
#endif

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

AFTER_HOURS_LOG_DEF void log_v(LogSeverity level, std::string_view message);

namespace detail {

// The sink. `args` points into the caller's frame, so these format before
// they return and store nothing of it. A throttled log_once_per never
// formats at all.
AFTER_HOURS_LOG_DEF void log_erased(LogSeverity level, std::string_view fmt,
                                    std::format_args args);
AFTER_HOURS_LOG_DEF void log_once_erased(LogSeverity level,
                                         std::chrono::nanoseconds interval,
                                         const char *file, unsigned int line,
                                         std::string_view fmt,
                                         std::format_args args);

} // namespace detail

#if AFTER_HOURS_LOG_BODIES
AFTER_HOURS_LOG_DEF void log_v(LogSeverity level, std::string_view message) {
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

namespace detail {

AFTER_HOURS_LOG_DEF void log_erased(LogSeverity level, std::string_view fmt,
                                    std::format_args args) {
  const std::string message = std::vformat(fmt, args);
  log_v(level, std::string_view{message});
}

AFTER_HOURS_LOG_DEF void log_once_erased(LogSeverity level,
                                         std::chrono::nanoseconds interval,
                                         const char *file, unsigned int line,
                                         std::string_view fmt,
                                         std::format_args args) {
  const std::string key =
      std::string(file) + ":" + std::to_string(line) + ":" + std::string(fmt);
  static std::unordered_map<std::string, std::chrono::steady_clock::time_point>
      last;
  static std::mutex mutex;
  const auto now = std::chrono::steady_clock::now();
  {
    std::lock_guard<std::mutex> lock(mutex);
    const auto it = last.find(key);
    if (it != last.end() && now - it->second < interval)
      return;
    last[key] = now;
  }
  log_erased(level, fmt, args);
}

} // namespace detail
#endif

template <typename... Args>
inline void log_v(LogSeverity level, std::format_string<Args...> fmt,
                  Args &&...args) {
  if (level < get_log_level())
    return;
  detail::log_erased(level, fmt.get(), std::make_format_args(args...));
}

} // namespace afterhours

template <typename... Args>
inline void log_trace(std::format_string<Args...> fmt, Args &&...args) {
  afterhours::log_v(afterhours::LogSeverity::LOG_TRACE, fmt,
                    std::forward<Args>(args)...);
}

template <typename... Args>
inline void log_info(std::format_string<Args...> fmt, Args &&...args) {
  afterhours::log_v(afterhours::LogSeverity::LOG_INFO, fmt,
                    std::forward<Args>(args)...);
}

template <typename... Args>
inline void log_warn(std::format_string<Args...> fmt, Args &&...args) {
  afterhours::log_v(afterhours::LogSeverity::LOG_WARN, fmt,
                    std::forward<Args>(args)...);
}

template <typename... Args>
inline void log_error(std::format_string<Args...> fmt, Args &&...args) {
  afterhours::log_v(afterhours::LogSeverity::LOG_ERROR, fmt,
                    std::forward<Args>(args)...);
}

template <typename... Args>
inline void log_clean(std::format_string<Args...>, Args &&...) {
  // For now, clean logging is disabled
}

namespace afterhours::detail {

// A format string that also remembers where it was written, so
// log_once_per can throttle each call site on its own.
template <typename... Args> struct once_format_string {
  std::format_string<Args...> fmt;
  std::source_location loc;
  template <typename T>
  consteval once_format_string(
      T &&s, std::source_location l = std::source_location::current())
      : fmt(std::forward<T>(s)), loc(l) {}
};

} // namespace afterhours::detail

// The int is a VENDOR_LOG_* level. Throttling keys on the call site and
// the format text, so two warnings never share a window just because
// they share a level. The map behind it is one map now, not one per
// duration and argument pack.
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
  afterhours::detail::log_once_erased(
      level, std::chrono::duration_cast<std::chrono::nanoseconds>(interval),
      fmt.loc.file_name(), fmt.loc.line(), fmt.fmt.get(),
      std::make_format_args(args...));
}

#undef AFTER_HOURS_LOG_DEF
#undef AFTER_HOURS_LOG_BODIES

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
