// default_logger_test.cpp
// Default logger: runtime minimum level, log_once_per throttling, and the
// raylib TraceLog route through log_sink_fn.

#include <cstdarg>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/logging.h>
#include <afterhours/src/warn_once.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static std::vector<std::string> captured;

static void capture_sink(const char *level, const char *message) {
  captured.emplace_back(std::string(level) + " " + message);
}

static bool captured_contains(const std::string &needle) {
  for (const auto &line : captured)
    if (line.find(needle) != std::string::npos)
      return true;
  return false;
}

static int captured_count(const std::string &needle) {
  int count = 0;
  for (const auto &line : captured)
    if (line.find(needle) != std::string::npos)
      count++;
  return count;
}

static int probe_hits = 0;

static void probe_callback(int, const char *, va_list) { probe_hits++; }

// One call site each, because that's what the throttle keys on.
static void log_gated_once() {
  log_once_per(std::chrono::milliseconds(10000), VENDOR_LOG_INFO, "gated once");
}
static void log_first_once() {
  log_once_per(std::chrono::milliseconds(50), VENDOR_LOG_WARN, "once per first");
}
static void warn_gated_once() {
  warn_once(0, "warn once after the level drops");
}
static void log_second_warning() {
  log_once_per(std::chrono::milliseconds(10000), VENDOR_LOG_WARN,
               "another warning");
}

int main() {
  log_sink_fn = &capture_sink;

  check(get_log_level() == LogSeverity::LOG_INFO,
        "default minimum level is LOG_INFO");
  captured.clear();
  log_trace("default trace hidden");
  check(!captured_contains("default trace hidden"),
        "trace is suppressed by default");
  log_info("default info shown");
  check(captured_contains("default info shown"),
        "info still emits by default");
  set_log_level(LogSeverity::LOG_TRACE);
  captured.clear();
  log_trace("trace now shown");
  check(captured_contains("trace now shown"),
        "set_log_level(LOG_TRACE) enables trace");

  set_log_level(LogSeverity::LOG_WARN);
  captured.clear();
  log_info("below the minimum");
  check(!captured_contains("below the minimum"),
        "set_log_level filters out lower levels");
  log_error("above the minimum");
  check(captured_contains("above the minimum"),
        "levels at or above the minimum still emit");
  set_log_level(LogSeverity::LOG_TRACE);
  captured.clear();
  log_info("back at trace minimum");
  check(captured_contains("back at trace minimum"),
        "resetting to LOG_TRACE restores info logging");

  set_log_level(LogSeverity::LOG_WARN);
  captured.clear();
  log_gated_once();
  check(!captured_contains("gated once"),
        "log_once_per is suppressed above its level");
  set_log_level(LogSeverity::LOG_TRACE);
  log_gated_once();
  check(captured_count("gated once") == 1,
        "a suppressed log_once_per does not consume the throttle window");

  captured.clear();
  log_first_once();
  log_first_once();
  check(captured_count("once per first") == 1,
        "log_once_per emits once inside the interval");
  check(captured_contains("[WARN] once per first"),
        "log_once_per emits at the level it was given");
  log_second_warning();
  check(captured_contains("[WARN] another warning"),
        "two warnings don't share a throttle window");
  std::this_thread::sleep_for(std::chrono::milliseconds(60));
  log_first_once();
  check(captured_count("once per first") == 2,
        "log_once_per emits again after the interval elapses");

  set_log_level(LogSeverity::LOG_ERROR);
  captured.clear();
  warn_gated_once();
  check(!captured_contains("warn once after the level drops"),
        "warn_once is suppressed above its level");
  set_log_level(LogSeverity::LOG_TRACE);
  warn_gated_once();
  warn_gated_once();
  check(captured_count("warn once after the level drops") == 1,
        "a suppressed warn_once does not consume the one warning");

  graphics::set_trace_log_level(graphics::TraceLogLevel::Warning);
  captured.clear();
  graphics::route_backend_logs(LogSeverity::LOG_INFO);
  raylib::TraceLog(raylib::LOG_INFO, "routed %s", "hello");
  check(captured_contains("routed hello"),
        "route_backend_logs lowers the raylib level so TraceLog reaches it");
  raylib::TraceLog(raylib::LOG_TRACE, "too quiet to route");
  check(!captured_contains("too quiet to route"),
        "the route drops entries below its minimum level");

  captured.clear();
  graphics::route_backend_logs(
      LogSeverity::LOG_TRACE,
      [](LogSeverity, std::string_view message) {
        return message.find("secret") == std::string_view::npos;
      });
  raylib::TraceLog(raylib::LOG_TRACE, "a trace routed line");
  check(captured_contains("trace routed"),
        "routing at LOG_TRACE lets raylib trace reach the callback");
  raylib::TraceLog(raylib::LOG_INFO, "a secret routed line");
  check(!captured_contains("secret routed"),
        "the route filter can reject a message");
  raylib::TraceLog(raylib::LOG_INFO, "a public routed line");
  check(captured_contains("public routed"),
        "the route filter lets other messages through");
  graphics::clear_backend_log_route();

  probe_hits = 0;
  raylib::SetTraceLogCallback(&probe_callback);
  raylib::TraceLog(raylib::LOG_INFO, "probe below restored level");
  check(probe_hits == 0,
        "clear_backend_log_route restores the raylib level from before routing");
  raylib::TraceLog(raylib::LOG_WARNING, "probe at restored level");
  check(probe_hits == 1, "the restored raylib level still passes warnings");
  raylib::SetTraceLogCallback(nullptr);

  set_log_level(LogSeverity::LOG_TRACE);
  log_sink_fn = nullptr;
  printf("default_logger_test: %d/%d checks passed\n", checks_passed,
         checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
