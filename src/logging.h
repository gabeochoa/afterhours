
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

// The one category the library itself logs under: the "Registered
// singleton ..." line per singleton at startup. Errors and warnings about
// singletons stay uncategorized, so quieting this category can never hide a
// problem. set_log_category_level(singleton_log_category, LogSeverity::LOG_WARN)
// is the whole recipe; the name is a constant so a typo can't quietly do
// nothing.
inline constexpr const char *singleton_log_category = "ecs.singleton";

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

inline void set_log_category_level(std::string_view, LogSeverity) {}

inline void clear_log_category_level(std::string_view) {}

inline LogSeverity get_log_category_level(std::string_view) {
  return get_log_level();
}

inline void set_log_source_location(bool) {}

inline bool log_source_location_shown() { return false; }

inline void set_log_category_prefix(bool) {}

inline bool log_category_prefix_shown() { return false; }

template <typename... Args>
inline void log_in_category(LogSeverity, std::string_view, const char *,
                            Args &&...) {}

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
#include <mutex>
#include <source_location>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>

// C++20 format-based logging with {} placeholders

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

namespace detail {

// A format string that also remembers where it was written. The location
// rides along on every log call, but nothing prints it until
// set_log_source_location(true) asks, so a game that changes nothing sees
// exactly the lines it saw before. The non-template constructor keeps a
// caller that stored a std::format_string compiling; its location is that
// call, which is the closest honest answer available.
template <typename... Args> struct located_format_string {
  std::format_string<Args...> fmt;
  std::source_location loc;
  template <typename T>
    requires(!std::same_as<std::decay_t<T>, located_format_string> &&
             !std::same_as<std::decay_t<T>, std::format_string<Args...>>)
  consteval located_format_string(
      T &&s, std::source_location l = std::source_location::current())
      : fmt(std::forward<T>(s)), loc(l) {}
  located_format_string(
      std::format_string<Args...> f,
      std::source_location l = std::source_location::current())
      : fmt(f), loc(l) {}
};

inline std::atomic<bool> &log_source_location_storage() {
  static std::atomic<bool> shown{false};
  return shown;
}

inline std::atomic<bool> &log_category_prefix_storage() {
  static std::atomic<bool> shown{false};
  return shown;
}

inline std::mutex &log_category_mutex() {
  static std::mutex mutex;
  return mutex;
}

inline std::unordered_map<std::string, LogSeverity> &log_category_levels() {
  static std::unordered_map<std::string, LogSeverity> levels;
  return levels;
}

// The threshold a line has to clear. A category with its own level uses
// that level INSTEAD of the global one, in both directions: raising
// ecs.singleton to LOG_WARN quiets startup chatter while the game's info
// lines keep flowing, and lowering one category to LOG_TRACE debugs that
// subsystem without turning the whole log up.
inline LogSeverity log_threshold(std::string_view category) {
  if (!category.empty()) {
    std::lock_guard<std::mutex> lock(log_category_mutex());
    const auto it = log_category_levels().find(std::string(category));
    if (it != log_category_levels().end())
      return it->second;
  }
  return get_log_level();
}

inline void emit_log(LogSeverity level, std::string_view category,
                     const std::source_location *loc,
                     std::string_view message) {
  if (level < log_threshold(category))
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
  std::string text;
  // Both prefixes default off, separately: source location is for finding
  // the call, the category tag is for reading a mixed log, and plenty of
  // games want one without the other.
  if (loc && log_source_location_storage().load(std::memory_order_relaxed)) {
    text += loc->file_name();
    text += ":";
    text += std::to_string(loc->line());
    text += ": ";
  }
  if (!category.empty() &&
      log_category_prefix_storage().load(std::memory_order_relaxed)) {
    text += "[";
    text += category;
    text += "] ";
  }
  text += message;
  static std::recursive_mutex mutex;
  std::lock_guard<std::recursive_mutex> lock(mutex);
  std::fprintf(stream, "%s %s\n", tag, text.c_str());
  if (log_sink_fn)
    log_sink_fn(tag, text.c_str());
}

} // namespace detail

// Category levels. A category is any string a game likes ("audio",
// "ecs.singleton"); an unset category follows the global level, and the
// empty category is the uncategorized line every existing call makes, so
// setting a level for "" does nothing rather than becoming a second global.
inline void set_log_category_level(std::string_view category,
                                   LogSeverity level) {
  if (category.empty())
    return;
  std::lock_guard<std::mutex> lock(detail::log_category_mutex());
  detail::log_category_levels()[std::string(category)] = level;
}

inline void clear_log_category_level(std::string_view category) {
  std::lock_guard<std::mutex> lock(detail::log_category_mutex());
  detail::log_category_levels().erase(std::string(category));
}

// The level a category effectively logs at: its own when set, the global
// level when not.
inline LogSeverity get_log_category_level(std::string_view category) {
  return detail::log_threshold(category);
}

// Prefix every line that knows its call site with "file:line: ". Off by
// default. Lines handed over already formatted (log_v with a string_view,
// a backend's routed log) have no call site worth printing and stay bare.
inline void set_log_source_location(bool shown) {
  detail::log_source_location_storage().store(shown,
                                              std::memory_order_relaxed);
}

inline bool log_source_location_shown() {
  return detail::log_source_location_storage().load(
      std::memory_order_relaxed);
}

// Prefix categorized lines with "[category] ". Off by default; the
// category still filters either way.
inline void set_log_category_prefix(bool shown) {
  detail::log_category_prefix_storage().store(shown,
                                              std::memory_order_relaxed);
}

inline bool log_category_prefix_shown() {
  return detail::log_category_prefix_storage().load(
      std::memory_order_relaxed);
}

inline void log_v(LogSeverity level, std::string_view message) {
  detail::emit_log(level, {}, nullptr, message);
}

template <typename... Args>
inline void log_v(LogSeverity level,
                  detail::located_format_string<std::type_identity_t<Args>...>
                      fmt,
                  Args &&...args) {
  if (level < get_log_level())
    return;
  const std::string message =
      std::format(fmt.fmt, std::forward<Args>(args)...);
  detail::emit_log(level, {}, &fmt.loc, message);
}

// Log one line under a category, filtered by that category's level when it
// has one. This is the only categorized entry point on purpose: four more
// global log_* names would collide with the macros replaced-logging hosts
// define, and the level reads fine at the call site.
template <typename... Args>
inline void log_in_category(
    LogSeverity level, std::string_view category,
    detail::located_format_string<std::type_identity_t<Args>...> fmt,
    Args &&...args) {
  if (level < detail::log_threshold(category))
    return;
  const std::string message =
      std::format(fmt.fmt, std::forward<Args>(args)...);
  detail::emit_log(level, category, &fmt.loc, message);
}

} // namespace afterhours

template <typename... Args>
inline void log_trace(
    afterhours::detail::located_format_string<
        std::type_identity_t<Args>...> fmt,
    Args &&...args) {
  afterhours::log_v(afterhours::LogSeverity::LOG_TRACE, fmt,
                    std::forward<Args>(args)...);
}

template <typename... Args>
inline void log_info(
    afterhours::detail::located_format_string<
        std::type_identity_t<Args>...> fmt,
    Args &&...args) {
  afterhours::log_v(afterhours::LogSeverity::LOG_INFO, fmt,
                    std::forward<Args>(args)...);
}

template <typename... Args>
inline void log_warn(
    afterhours::detail::located_format_string<
        std::type_identity_t<Args>...> fmt,
    Args &&...args) {
  afterhours::log_v(afterhours::LogSeverity::LOG_WARN, fmt,
                    std::forward<Args>(args)...);
}

template <typename... Args>
inline void log_error(
    afterhours::detail::located_format_string<
        std::type_identity_t<Args>...> fmt,
    Args &&...args) {
  afterhours::log_v(afterhours::LogSeverity::LOG_ERROR, fmt,
                    std::forward<Args>(args)...);
#if defined(AFTER_HOURS_LOG_ERROR_ABORTS)
  // Opt-in, off by default, and only here. A game whose own logger
  // asserted on errors loses that quietly when it adopts this one, and
  // this restores it: the line prints and reaches the sink first, then the
  // process aborts. log_v at LOG_ERROR does not abort, because routed
  // backend errors arrive that way and nobody asked for raylib to kill the
  // game; VALIDATE and missing singletons abort on their own either way.
  std::fflush(stderr);
  std::fflush(stdout);
  std::abort();
#endif
}

template <typename... Args>
inline void log_clean(std::format_string<Args...>, Args &&...) {
  // For now, clean logging is disabled
}

// The int is a VENDOR_LOG_* level. Throttling keys on the call site and
// the format text, so two warnings never share a window just because
// they share a level.
template <typename Duration, typename... Args>
inline void log_once_per(
    Duration interval, int vendor_level,
    afterhours::detail::located_format_string<std::type_identity_t<Args>...> fmt,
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
  const std::string message =
      std::format(fmt.fmt, std::forward<Args>(args)...);
  afterhours::detail::emit_log(level, {}, &fmt.loc, message);
}

#else

#include <string_view>

namespace afterhours {

inline void set_log_level(LogSeverity) {}

inline LogSeverity get_log_level() { return LogSeverity::LOG_INFO; }

inline void log_v(LogSeverity, std::string_view) {}

template <typename... Args>
inline void log_v(LogSeverity, const char *, Args &&...) {}

inline void set_log_category_level(std::string_view, LogSeverity) {}

inline void clear_log_category_level(std::string_view) {}

inline LogSeverity get_log_category_level(std::string_view) {
  return get_log_level();
}

inline void set_log_source_location(bool) {}

inline bool log_source_location_shown() { return false; }

inline void set_log_category_prefix(bool) {}

inline bool log_category_prefix_shown() { return false; }

template <typename... Args>
inline void log_in_category(LogSeverity, std::string_view, const char *,
                            Args &&...) {}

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
