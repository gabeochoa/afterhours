// logging_stubs_test.cpp
// set_log_level/get_log_level/log_v must compile under lean and replaced
// logging, where the std::format logger is absent. Built twice: lean by
// default, replaced with LOGGING_STUBS_REPLACE.

#if defined(LOGGING_STUBS_REPLACE)
#define AFTER_HOURS_REPLACE_LOGGING
// The shape nine games actually use: a global LogLevel whose macros
// expand inside namespace afterhours. Ours is LogSeverity for exactly
// this reason.
enum class LogLevel { LOG_TRACE, LOG_INFO, LOG_WARN, LOG_ERROR };
template <typename... Args>
inline void host_log_me(LogLevel, const char *, Args &&...) {}
#define log_trace(...) host_log_me(LogLevel::LOG_TRACE, __VA_ARGS__)
#define log_info(...) host_log_me(LogLevel::LOG_INFO, __VA_ARGS__)
#define log_warn(...) host_log_me(LogLevel::LOG_WARN, __VA_ARGS__)
#define log_error(...) host_log_me(LogLevel::LOG_ERROR, __VA_ARGS__)
#define log_once_per(...) do {} while (0)
#else
#define AFTER_HOURS_LEAN_LOGGING
#endif

#include <chrono>
#include <cstdio>
#include <string_view>

#include <afterhours/src/logging.h>

namespace afterhours {
// A host log macro expanding in here must still find the host's level.
inline void logging_stub_probe() { log_warn("probe"); }
} // namespace afterhours

int main() {
  afterhours::set_log_level(afterhours::LogSeverity::LOG_TRACE);
  if (afterhours::get_log_level() != afterhours::LogSeverity::LOG_INFO) {
    std::fprintf(stderr, "stub get_log_level should report LOG_INFO\n");
    return 1;
  }
  afterhours::log_v(afterhours::LogSeverity::LOG_ERROR, "stub {}", 1);
  afterhours::log_v(afterhours::LogSeverity::LOG_INFO,
                    std::string_view{"stub view"});
  log_trace("stub trace {}", 1);
  log_info("stub info");
  log_once_per(std::chrono::milliseconds(1), 7, "stub once");
  // Categories and prefixes belong to the built-in logger, but the names
  // still have to compile where it isn't, or a game can't keep one call
  // site across configurations.
  afterhours::set_log_category_level(afterhours::singleton_log_category,
                                     afterhours::LogSeverity::LOG_WARN);
  afterhours::clear_log_category_level("audio");
  afterhours::set_log_source_location(true);
  afterhours::set_log_category_prefix(true);
  if (afterhours::log_source_location_shown() ||
      afterhours::log_category_prefix_shown() ||
      afterhours::get_log_category_level("audio") !=
          afterhours::LogSeverity::LOG_INFO) {
    std::fprintf(stderr, "stub category knobs should stay off\n");
    return 1;
  }
  afterhours::log_in_category(afterhours::LogSeverity::LOG_INFO, "audio",
                              "stub categorized {}", 1);
  std::printf("logging_stubs_test: ok\n");
  return 0;
}
