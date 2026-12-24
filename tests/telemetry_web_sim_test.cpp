// telemetry_web_sim_test.cpp
// The Emscripten arm of telemetry_transport.h, compiled the way
// crash_handler_web_sim_test compiles its web path: -D__EMSCRIPTEN__ with
// tests/web_sim on the include path, since there's no emcc here.
//
// That mock's EM_ASM is variadic and discards everything, which is the only
// thing a C++ macro can do with JS containing commas. So this file proves
// the C++ around the blocks -- the fetch transport and the headers it builds,
// the localStorage install-id path with nothing stored, provider selection,
// the missing <filesystem> -- and then hands the JS itself to
// web_sim/telemetry_js_probe.mjs, which runs those exact bytes in Node. The
// headers JSON the probe parses is the string headers_json() produced here,
// passed on the command line rather than rebuilt in JS.
//
// Still not a browser: no real fetch, no wasm memory, no CORS. A machine
// without Node runs the C++ half and says so.
//
// Build (from tests/):  make telemetry_web_sim_test

#include <afterhours/src/plugins/telemetry_transport.h>

#include <cstdio>
#include <cstdlib>
#include <string>

#ifndef __EMSCRIPTEN__
#error "this test only means anything under the web sim"
#endif
#ifdef AFTERHOURS_TELEMETRY_HAS_HTTPLIB
#error "the web arm must not pull in the desktop http sender"
#endif

using namespace afterhours;
namespace tt = afterhours::telemetry_transport;

#ifndef AFTERHOURS_TELEMETRY_HEADER
#define AFTERHOURS_TELEMETRY_HEADER "../src/plugins/telemetry_transport.h"
#endif
#ifndef AFTERHOURS_TELEMETRY_PROBE
#define AFTERHOURS_TELEMETRY_PROBE "web_sim/telemetry_js_probe.mjs"
#endif

static int run_count = 0, passed = 0;
static void check(bool ok, const char *what) {
  run_count++;
  if (ok)
    passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what);
}

int main() {
  // Provider selection picks fetch, not the log transport.
  auto provider = tt::make_http_json_provider(
      "https://example.invalid/c", {{"X-Test-Client", "telemetry \"quoted\" test"}});
  check(provider->transport->name() == "fetch", "web uses the fetch transport");
  check(provider->name() == "http-json", "behind the same JSON provider");

  // The headers bytes the JS will parse.
  const tt::Request request{
      .url = "https://example.invalid/c",
      .body = "{}",
      .content_type = "application/json",
      .headers = {{"X-Test-Client", "telemetry \"quoted\" test"}}};
  const std::string headers = tt::FetchTransport::headers_json(request);
  check(Json::parse(headers)["Content-Type"].get<std::string>() ==
            "application/json",
        "headers JSON carries the content type");
  check(Json::parse(headers)["X-Test-Client"].get<std::string>() ==
            "telemetry \"quoted\" test",
        "and an escaped game header");
  // A game header may not quietly replace the content type the provider set:
  // it can, in fact, and that's the caller's call. Pin whichever it is.
  tt::Request overriding = request;
  overriding.headers = {{"Content-Type", "text/plain"}};
  check(Json::parse(tt::FetchTransport::headers_json(overriding))["Content-Type"]
                .get<std::string>() == "text/plain",
        "an explicit header wins over the default content type");

  tt::FetchTransport transport;
  check(transport.post(request), "post hands off and says so");

  // Nothing stored, since the mock's EM_ASM leaves the buffer zeroed. That's
  // the same thing localStorage returning null produces, so the client mints
  // an id and tries to persist it.
  std::int64_t now = 1733000000000;
  tt::Client client(
      tt::Config{.game_id = "testgame", .now_ms = [&] { return now; }},
      std::move(provider));
  check(client.enabled(), "the client comes up on web");
  check(client.first_start(), "with nothing stored it's a first start");
  check(UUID::parse(client.install_id()).has_value() &&
            UUID::parse(client.install_id())->version() == 4,
        "and it mints a v4 install id");
  check(UUID::parse(client.session_id())->version() == 7,
        "with a v7 session id");
  check(client.context().platform == "web", "the platform is web, not a store");

  client.track("floor_complete", {{"score", std::int64_t{1200}}});
  check(client.flush(), "a batch flushes through fetch");
  check(client.sent_batches() == 1 && client.queued_count() == 0,
        "and the queue drains");

  // Consent still holds on this arm: no ids, and no localStorage read.
  tt::Client refused(
      tt::Config{.enabled = false, .game_id = "testgame"},
      tt::make_http_json_provider("https://example.invalid/c"));
  check(refused.install_id().empty() && refused.session_id().empty(),
        "a disabled web client has no ids");

  // Now the JS itself.
  const std::string command = "node '" AFTERHOURS_TELEMETRY_PROBE "' '"
                              AFTERHOURS_TELEMETRY_HEADER "' '" + headers +
                              "'";
  const int rc = std::system(command.c_str());
  if (rc == 127 << 8 || rc == -1) {
    std::printf("  SKIP: no node here, so the EM_ASM JavaScript didn't run\n");
  } else {
    check(rc == 0, "the EM_ASM JavaScript runs and behaves (Node probe)");
  }

  std::printf("%d/%d checks passed\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}
