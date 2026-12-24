// The NSURLSession unit compiles, links and refuses junk before any
// socket exists. CI has no business opening a connection, so the real
// localhost round trip stays local evidence in the PR.
#include <afterhours/src/plugins/telemetry_transport.h>

#include <cstdio>

int main() {
  using namespace afterhours;
  auto transport = make_native_telemetry_transport();
  if (!transport || transport->name() != "nsurlsession") {
    std::printf("  FAIL: native transport missing\n");
    return 1;
  }
  const char *bad[] = {"", "telemetry.example.invalid", "file:///tmp/x",
                       "https://", "https://exa mple.invalid/"};
  for (const char *endpoint : bad) {
    if (transport->post(endpoint, "{}", "application/json", 100).outcome !=
        TelemetryPostOutcome::Permanent) {
      std::printf("  FAIL: bad endpoint not refused: %s\n", endpoint);
      return 1;
    }
  }
  std::printf("All 6 checks passed\n");
  return 0;
}
