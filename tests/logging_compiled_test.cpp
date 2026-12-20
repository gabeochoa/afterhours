// logging_compiled_test.cpp
// AFTER_HOURS_COMPILED_LOGGING, with src/logging.cpp and a second TU in the
// target (see tests/Makefile).
//
// Moving the sink out of the header is only worth anything if the TUs still
// share one logger: one level, one sink, one throttle map, and arguments
// formatted by the TU that never saw their types. A custom formatter is the
// case that would break if the erasure were wrong, and a formatter that
// counts its calls shows a suppressed or throttled log never formats.

#include <afterhours/src/logging.h>

#include <chrono>
#include <cstdio>
#include <format>
#include <string>
#include <string_view>
#include <vector>

void logging_compiled_probe_log();
void logging_compiled_probe_once();

namespace {

int checks_run = 0;
int checks_failed = 0;

void check(bool ok, const char *what) {
  checks_run++;
  if (!ok) {
    checks_failed++;
    std::fprintf(stderr, "  FAIL: %s\n", what);
  }
}

std::vector<std::string> captured;

void capture_sink(const char *level, const char *message) {
  captured.emplace_back(std::string(level) + " " + message);
}

bool captured_has(const std::string &line) {
  for (const auto &l : captured)
    if (l == line)
      return true;
  return false;
}

int captured_count(const std::string &line) {
  int count = 0;
  for (const auto &l : captured)
    if (l == line)
      count++;
  return count;
}

int formats = 0;

struct Counted {
  int value;
};

} // namespace

template <> struct std::formatter<Counted> {
  constexpr auto parse(std::format_parse_context &ctx) { return ctx.begin(); }

  auto format(const Counted &counted, std::format_context &ctx) const {
    formats++;
    return std::format_to(ctx.out(), "counted({})", counted.value);
  }
};

void log_counted_once() {
  log_once_per(std::chrono::seconds(60), VENDOR_LOG_WARN, "counted {}",
               Counted{7});
}

int main() {
  using namespace afterhours;
  log_sink_fn = &capture_sink;
  set_log_level(LogSeverity::LOG_TRACE);

  std::string text = "text";
  const std::string fixed = "fixed";
  char buffer[] = "buffer";
  log_info("main {} {:.2f} {} {} {} {} {}", 1, 2.675, text, fixed, buffer,
           "literal", Counted{3});
  check(captured_has("[INFO] main 1 2.67 text fixed buffer literal counted(3)"),
        "a custom formatter and every argument spelling reach the sink");
  check(formats == 1, "the custom formatter ran once");

  logging_compiled_probe_log();
  check(captured_has("[INFO] probe info 1"), "another TU logs to the same sink");
  check(captured_has("[ERROR] probe error 2.67"), "and at its own levels");

  log_v(LogSeverity::LOG_WARN, std::string_view{"already formatted"});
  check(captured_has("[WARN] already formatted"), "log_v takes a message as it is");

  // One level for the target, set here and obeyed over there.
  set_log_level(LogSeverity::LOG_ERROR);
  captured.clear();
  logging_compiled_probe_log();
  check(!captured_has("[INFO] probe info 1"), "the level set in one TU filters another");
  check(captured_has("[ERROR] probe error 2.67"), "without filtering what is above it");
  log_info("suppressed {}", Counted{4});
  check(formats == 1, "a suppressed log formats nothing");

  set_log_level(LogSeverity::LOG_TRACE);
  captured.clear();
  logging_compiled_probe_once();
  logging_compiled_probe_once();
  check(captured_count("[WARN] probe once 2") == 1,
        "log_once_per throttles across the compiled sink");
  log_counted_once();
  log_counted_once();
  check(captured_count("[WARN] counted counted(7)") == 1,
        "a second call site gets its own window");
  check(formats == 2, "and a throttled log formats nothing");

  log_clean("clean {}", Counted{5});
  check(formats == 2, "log_clean stays disabled");

  log_sink_fn = nullptr;
  std::printf("logging_compiled_test: %d/%d checks passed\n",
              checks_run - checks_failed, checks_run);
  return checks_failed == 0 ? 0 : 1;
}
