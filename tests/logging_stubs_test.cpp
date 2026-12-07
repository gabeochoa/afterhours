// logging_stubs_test.cpp
// set_log_level/get_log_level/log_v must compile under lean and replaced
// logging, where the std::format logger is absent. Built twice: lean by
// default, replaced with LOGGING_STUBS_REPLACE.

#if defined(LOGGING_STUBS_REPLACE)
#define AFTER_HOURS_REPLACE_LOGGING
#define log_trace(...) do {} while (0)
#define log_info(...) do {} while (0)
#define log_warn(...) do {} while (0)
#define log_error(...) do {} while (0)
#define log_once_per(...) do {} while (0)
#else
#define AFTER_HOURS_LEAN_LOGGING
#endif

#include <chrono>
#include <cstdio>
#include <string_view>

#include <afterhours/src/logging.h>

int main() {
  afterhours::set_log_level(afterhours::LogLevel::LOG_TRACE);
  if (afterhours::get_log_level() != afterhours::LogLevel::LOG_INFO) {
    std::fprintf(stderr, "stub get_log_level should report LOG_INFO\n");
    return 1;
  }
  afterhours::log_v(afterhours::LogLevel::LOG_ERROR, "stub {}", 1);
  afterhours::log_v(afterhours::LogLevel::LOG_INFO,
                    std::string_view{"stub view"});
  log_trace("stub trace {}", 1);
  log_info("stub info");
  log_once_per(std::chrono::milliseconds(1), 7, "stub once");
  std::printf("logging_stubs_test: ok\n");
  return 0;
}
