// telemetry_http_test.cpp
// The leaf transport against a real server on an ephemeral localhost port,
// so the provider that moved out of telemetry.h is still shown sending a
// GET with the query escaped, and still reporting what it cannot send.
//
// Some sandboxes bind loopback but refuse the connect. That is probed with
// a plain client first, and only the network half is skipped there: the
// parsing and refusal checks always run, and CI gets the whole thing.

#define AFTER_HOURS_USE_NONE
#include <afterhours/src/plugins/telemetry_http.h>

#include <cstdio>
#include <string>
#include <thread>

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

} // namespace

int main() {
  telemetry_detail::EndpointParts parsed;
  check(telemetry_detail::parse_http_endpoint("http://example.test", parsed) &&
            parsed.host == "example.test" && parsed.path == "/" &&
            parsed.port == 80,
        "a bare host gets the default path and port");
  check(telemetry_detail::parse_http_endpoint(
            "http://127.0.0.1:8787/v1/ingest", parsed) &&
            parsed.host == "127.0.0.1" && parsed.path == "/v1/ingest" &&
            parsed.port == 8787,
        "host, port, and path come apart");
  check(telemetry_detail::url_encode("a b&c=d") == "a%20b%26c%3Dd",
        "query values are escaped");
  check(telemetry_detail::url_encode("keep-_.~9") == "keep-_.~9",
        "unreserved characters are left alone");

  HttpGetTelemetryProvider provider;
  check(!provider.send_get("https://127.0.0.1/v1/ingest", {}),
        "https is still refused rather than sent in the clear");
  check(!provider.send_get("not a url", {}), "a non-URL endpoint is refused");
  check(!provider.send_get("http://127.0.0.1:notaport/v1", {}),
        "a bad port is refused");

  std::string target;
  std::string method;
  httplib::Server server;
  server.Get("/health", [](const httplib::Request &,
                           httplib::Response &response) {
    response.set_content("ok", "text/plain");
  });
  server.Get("/v1/ingest", [&](const httplib::Request &request,
                               httplib::Response &response) {
    target = request.target;
    method = request.method;
    response.set_content("ok", "text/plain");
  });
  server.Get("/fail", [](const httplib::Request &, httplib::Response &response) {
    response.status = 500;
  });
  const int port = server.bind_to_any_port("127.0.0.1");
  check(port > 0, "server binds an ephemeral port");
  if (port <= 0)
    return 1;
  std::thread serving([&] { server.listen_after_bind(); });
  server.wait_until_ready();

  httplib::Client probe("127.0.0.1", port);
  probe.set_connection_timeout(2, 0);
  probe.set_read_timeout(2, 0);
  if (!probe.Get("/health")) {
    std::printf("  SKIP: loopback connect refused here, network half not run\n");
  } else {
    const std::string base = "http://127.0.0.1:" + std::to_string(port);
    check(provider.send_get(base + "/v1/ingest",
                            {{"event", "level enter"}, {"level_id", "a&b"}}),
          "a 200 is a sent event");
    check(method == "GET", "the transport sends a GET");
    check(target.starts_with("/v1/ingest?"), "the path reaches the server");
    check(target.find("event=level%20enter") != std::string::npos,
          "spaces are escaped in the query");
    check(target.find("level_id=a%26b") != std::string::npos,
          "an ampersand in a field does not split the query");
    check(!provider.send_get(base + "/fail", {{"event", "x"}}),
          "a 500 is not a sent event, so the queue retries it");
  }

  server.stop();
  serving.join();
  std::printf("telemetry_http_test: %d/%d checks passed\n",
              checks_run - checks_failed, checks_run);
  return checks_failed == 0 ? 0 : 1;
}
