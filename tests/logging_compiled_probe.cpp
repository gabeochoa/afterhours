// The other TU in logging_compiled_test. It includes logging.h and nothing
// else of the library, which is the shape of a game file that only logs.

#include <afterhours/src/logging.h>

#include <chrono>

void logging_compiled_probe_log() {
  log_info("probe info {}", 1);
  log_error("probe error {:.2f}", 2.675);
}

void logging_compiled_probe_once() {
  log_once_per(std::chrono::seconds(60), VENDOR_LOG_WARN, "probe once {}", 2);
}
