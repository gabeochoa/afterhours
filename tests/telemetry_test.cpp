// telemetry_test.cpp
// Telemetry without a transport. This used to parse cpp-httplib anyway,
// because telemetry.h tested __has_include("httplib.h") and vendor/ is on
// everyone's include path. The #error is the test: if httplib comes back
// through telemetry.h, this file stops compiling.

#define AFTER_HOURS_USE_NONE
#include <afterhours/src/plugins/telemetry.h>

#if defined(CPPHTTPLIB_HTTPLIB_H) || defined(AFTERHOURS_HAS_CPP_HTTPLIB)
#error "telemetry.h includes cpp-httplib again; the transport belongs in telemetry_http.h"
#endif

#include <cstdio>
#include <memory>
#include <string>

using namespace afterhours;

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

struct CapturingProvider : TelemetryProvider {
  std::string endpoint;
  TelemetryFields query;
  int sends = 0;

  bool send_get(const std::string &endpoint_,
                const TelemetryFields &query_) override {
    endpoint = endpoint_;
    query = query_;
    sends++;
    return true;
  }
};

CapturingProvider *captured = nullptr;

} // namespace

int main() {
  SystemManager systems;
  telemetry::Config config;
  config.endpoint = "http://127.0.0.1:8787/v1/ingest";
  config.game_version = "test-1";
  auto provider = std::make_unique<CapturingProvider>();
  captured = provider.get();
  telemetry::init(config, std::move(provider));
  telemetry::enforce_singletons(systems);
  telemetry::register_update_systems(systems);

  telemetry::track_custom("level_enter", {{"level_id", "one"}});
  systems.run(1.f / 60.f);

  check(captured->sends == 1, "one queued event reaches the provider");
  check(captured->endpoint == config.endpoint, "endpoint passes through");
  check(captured->query["event"] == "level_enter", "event name is in the query");
  check(captured->query["level_id"] == "one", "caller fields are in the query");
  check(captured->query["ver"] == "test-1", "version is in the query");
  check(!captured->query["session"].empty(), "session id is in the query");

  // A second track with nothing queued between ticks sends nothing extra.
  systems.run(1.f / 60.f);
  check(captured->sends == 1, "a flushed queue stays flushed");
  telemetry::shutdown();

  NoopTelemetryProvider noop;
  check(noop.send_get(config.endpoint, {}), "the noop provider needs no transport");

  std::printf("telemetry_test: %d/%d checks passed\n",
              checks_run - checks_failed, checks_run);
  return checks_failed == 0 ? 0 : 1;
}
