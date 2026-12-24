// The web hooks link when two translation units include telemetry.h, and
// they drive the same client a browser event would. This is a simulation:
// it proves symbol shape and hook bodies, not a real browser.
#define AFTER_HOURS_USE_NONE 1
#include <afterhours/src/plugins/telemetry.h>

#include <cstdio>
#include <string>
#include <vector>

void telemetry_probe_pagehide();
void telemetry_probe_visibility();
void telemetry_probe_pageshow();

using namespace afterhours;

namespace {
int checks = 0;
int failures = 0;
void check(bool condition, const char *what) {
  ++checks;
  if (!condition) {
    ++failures;
    std::printf("  FAIL: %s\n", what);
  }
}

std::vector<std::string> bodies;
struct Fake : TelemetryTransport {
  TelemetryPostResult post(const std::string &, const std::string &body,
                           const std::string &, int) override {
    bodies.push_back(body);
    return TelemetryPostResult::success();
  }
};
}  // namespace

int main() {
  EntityCollection coll;
  EntityHelper::ScopedCollection scope(coll);
  telemetry::Config config;
  config.endpoint = "https://telemetry.example.invalid/events";
  config.consent = TelemetryConsent::Allowed;
  telemetry::init(config, std::make_unique<Fake>());
  check(telemetry::status().install_id_present,
        "the web path mints identifiers without a worker thread");

  int resumes = 0;
  telemetry::set_web_lifecycle(
      {.on_exit = [] { telemetry::track_event("quit"); },
       .on_resume = [&] { ++resumes; }});
  telemetry::track_event("pending");
  telemetry_probe_visibility();
  check(bodies.size() == 1, "visibility hook from the other TU flushes");
  telemetry_probe_pagehide();
  check(bodies.size() == 2 &&
            bodies.back().find("quit") != std::string::npos,
        "pagehide tracks the game's exit event, then flushes");
  telemetry_probe_pageshow();
  check(resumes == 1, "pageshow reaches the game");

  telemetry::set_consent(TelemetryConsent::Denied);
  telemetry::track_event("refused");
  telemetry_probe_pagehide();
  check(bodies.size() == 2, "hooks don't outrank consent");
  telemetry::shutdown();
  if (failures == 0) std::printf("All %d checks passed\n", checks);
  return failures == 0 ? 0 : 1;
}
