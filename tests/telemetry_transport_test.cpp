// telemetry_transport_test.cpp
// The client, the JSON, and one real post. Most checks run against
// CaptureTransport with an injected clock, which is the point of the split:
// batching, retries and consent shouldn't need a network to prove. Two
// checks do use the vendored httplib sender against a loopback server this
// test starts itself, because "post" is exactly the claim a fake can't make.
// Nothing leaves the machine and there's no endpoint here but 127.0.0.1.
//
// Build (from tests/):  make telemetry_transport_test

#include <afterhours/src/plugins/telemetry_transport.h>
// The GET plugin too: both must fit in one TU. This order is the one an
// HTTPS build needs, since telemetry.h includes httplib without OpenSSL.
#include <afterhours/src/plugins/telemetry.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace afterhours;
namespace tt = afterhours::telemetry_transport;

static int tests_run = 0, tests_passed = 0;
static void check(bool cond, const char *expr, const char *file, int line) {
  tests_run++;
  if (cond)
    tests_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (%s:%d)\n", expr, file, line);
}
#define CHECK(expr) check((expr), #expr, __FILE__, __LINE__)

// A client wired to a capture transport and a clock the test moves by hand.
struct Harness {
  std::int64_t now = 1000000;
  tt::CaptureTransport *capture = nullptr;
  std::unique_ptr<tt::Client> client;

  explicit Harness(tt::Config cfg = {}) {
    if (cfg.game_id.empty())
      cfg.game_id = "testgame";
    cfg.now_ms = [this] { return now; };
    auto transport = std::make_unique<tt::CaptureTransport>();
    capture = transport.get();
    client = std::make_unique<tt::Client>(
        std::move(cfg),
        std::make_unique<tt::HttpJsonProvider>(
            "http://127.0.0.1/collect", std::move(transport)));
  }

  Json last_body() const { return Json::parse(capture->requests.back().body); }
  std::size_t events_in(std::size_t request) const {
    return Json::parse(capture->requests[request].body)["events"].size();
  }
  std::string event_name(std::size_t request, std::size_t index) const {
    return Json::parse(capture->requests[request].body)["events"][index]
               ["event"]
                   .get<std::string>();
  }
};

static std::filesystem::path temp_dir(const char *name) {
  auto dir = std::filesystem::temp_directory_path() /
             (std::string("ah-telemetry-") + name + "-" +
              uuid::generate_v4().to_string());
  std::filesystem::create_directories(dir);
  return dir;
}

void test_batching_and_json_shape() {
  Harness h(tt::Config{.game_version = "1.2.3",
                       .build_id = "abc123",
                       .platform = "test",
                       .max_batch = 3,
                       .install_id_override =
                           "018f2e3a-7b4c-4def-8abc-def012345678",
                       .session_id_override =
                           "018f2e3a-7b4c-7def-8abc-def012345678"});
  for (int i = 0; i < 7; i++)
    h.client->track("e" + std::to_string(i));
  CHECK(h.capture->requests.empty()); // tracking alone sends nothing
  CHECK(h.client->flush());
  CHECK(h.capture->requests.size() == 3);
  CHECK(h.events_in(0) == 3 && h.events_in(1) == 3 && h.events_in(2) == 1);
  CHECK(h.event_name(0, 0) == "e0" && h.event_name(2, 0) == "e6");
  CHECK(h.client->queued_count() == 0 && h.client->sent_batches() == 3);
  CHECK(h.client->sent_events() == 7 && h.client->dropped_events() == 0);

  const tt::Request &req = h.capture->requests[0];
  CHECK(req.url == "http://127.0.0.1/collect");
  CHECK(req.content_type == "application/json");
  const Json body = Json::parse(req.body);
  CHECK(body["game"].get<std::string>() == "testgame");
  CHECK(body["game_version"].get<std::string>() == "1.2.3");
  CHECK(body["build"].get<std::string>() == "abc123");
  CHECK(body["platform"].get<std::string>() == "test");
  CHECK(body["install_id"].get<std::string>() ==
        "018f2e3a-7b4c-4def-8abc-def012345678");
  CHECK(body["session_id"].get<std::string>() ==
        "018f2e3a-7b4c-7def-8abc-def012345678");
  CHECK(body["events"][0]["ts"].get<std::int64_t>() == 1000000);
  // Empty props serialize as an object, not null or an absent key.
  CHECK(body["events"][0]["props"].is_object());
}

void test_typed_props_keep_their_types() {
  Harness h;
  Json histogram = Json::object();
  histogram["buckets"] = Json(std::vector<int>{1, 4, 9});
  h.client->track(
      "floor_complete",
      {{"name", tt::prop_str("lobby \"quoted\" \\ tab\t")},
       {"score", std::int64_t{-1200}},
       {"big", std::int64_t{9007199254740993LL}},
       {"seconds", 12.5},
       {"first", true},
       {"missing", std::nan("")},
       {"huge", std::numeric_limits<double>::infinity()}},
      histogram);
  CHECK(h.client->flush());
  const std::string raw = h.capture->requests[0].body;
  const Json props = h.last_body()["events"][0]["props"];
  CHECK(props["name"].is_string());
  CHECK(props["name"].get<std::string>() == "lobby \"quoted\" \\ tab\t");
  CHECK(props["score"].is_number_integer() &&
        props["score"].get<std::int64_t>() == -1200);
  // Past 2^53, where a double would have quietly rounded it.
  CHECK(props["big"].get<std::int64_t>() == 9007199254740993LL);
  CHECK(props["seconds"].is_number_float() &&
        props["seconds"].get<double>() == 12.5);
  CHECK(props["first"].is_boolean() && props["first"].get<bool>());
  // JSON has no NaN or infinity, and 0.0 would read as a real measurement.
  CHECK(props["missing"].is_null() && props["huge"].is_null());
  CHECK(props["event_data"]["buckets"].size() == 3);
  CHECK(props["event_data"]["buckets"][2].get<std::int64_t>() == 9);
  // Booleans and numbers aren't quoted on the wire.
  CHECK(raw.find("\"first\":true") != std::string::npos);
  CHECK(raw.find("\"score\":-1200") != std::string::npos);
}

void test_bad_utf8_costs_one_prop_not_the_batch() {
  Harness h;
  h.client->track("a", {{"text", tt::prop_str(std::string("ok\xFF\xFE") + "x")}});
  h.client->track("b", {{"n", std::int64_t{1}}});
  CHECK(h.client->flush());
  CHECK(h.capture->requests.size() == 1 && h.events_in(0) == 2);
  const std::string text =
      h.last_body()["events"][0]["props"]["text"].get<std::string>();
  CHECK(text.rfind("ok", 0) == 0 && text.back() == 'x');
  CHECK(text.find("\xEF\xBF\xBD") != std::string::npos);
}

void test_failure_keeps_the_batch_and_backs_off() {
  Harness h(tt::Config{.max_batch = 2,
                       .flush_interval_s = 1.f,
                       .max_send_attempts = 4,
                       .retry_base_ms = 1000});
  h.client->track("a");
  h.client->track("b");
  h.client->track("c");
  h.capture->result = false;
  CHECK(!h.client->flush());
  // One post tried, nothing lost, and the third event wasn't attempted
  // while the backend is down.
  CHECK(h.capture->requests.size() == 1);
  CHECK(h.client->queued_count() == 3 && h.client->dropped_events() == 0);
  CHECK(h.client->retry_at_ms() == h.now + 1000);

  // The automatic path respects backoff even though the interval elapsed.
  h.client->update(10.f);
  CHECK(h.capture->requests.size() == 1);
  h.now += 999;
  h.client->update(10.f);
  CHECK(h.capture->requests.size() == 1);
  h.now += 1;
  h.client->update(10.f);
  CHECK(h.capture->requests.size() == 2);
  // Second consecutive failure doubles the wait.
  CHECK(h.client->retry_at_ms() == h.now + 2000);

  // Backend back: an explicit flush doesn't wait out the backoff, and the
  // retained events go first, in order.
  h.capture->result = true;
  CHECK(h.client->flush());
  CHECK(h.capture->requests.size() == 4);
  CHECK(h.event_name(2, 0) == "a" && h.event_name(2, 1) == "b");
  CHECK(h.event_name(3, 0) == "c");
  CHECK(h.client->queued_count() == 0 && h.client->dropped_events() == 0);
  CHECK(h.client->retry_at_ms() == 0);
}

void test_attempts_run_out_and_the_queue_moves_on() {
  Harness h(tt::Config{.max_batch = 2, .max_send_attempts = 3});
  h.client->track("a");
  h.client->track("b");
  h.client->track("c");
  h.capture->result = false;
  for (int i = 0; i < 3; i++)
    CHECK(!h.client->flush());
  // a and b used their three attempts. c never got one, so it survives.
  CHECK(h.client->dropped_events() == 2);
  CHECK(h.client->queued_count() == 1);
  h.capture->result = true;
  CHECK(h.client->flush());
  CHECK(h.event_name(h.capture->requests.size() - 1, 0) == "c");
}

void test_queue_cap_drops_the_oldest() {
  Harness h(tt::Config{.max_queue = 3});
  for (int i = 0; i < 5; i++)
    h.client->track("e" + std::to_string(i));
  CHECK(h.client->queued_count() == 3 && h.client->dropped_events() == 2);
  CHECK(h.client->flush());
  CHECK(h.event_name(0, 0) == "e2" && h.event_name(0, 2) == "e4");
  h.client->track(""); // no name, no event
  CHECK(h.client->queued_count() == 0);
}

void test_update_flushes_on_interval_or_a_full_batch() {
  Harness h(tt::Config{.max_batch = 2, .flush_interval_s = 30.f});
  h.client->track("a");
  h.client->update(29.f);
  CHECK(h.capture->requests.empty());
  h.client->update(1.f);
  CHECK(h.capture->requests.size() == 1);
  h.client->track("b");
  h.client->track("c");
  h.client->update(0.016f); // a full batch doesn't wait out the interval
  CHECK(h.capture->requests.size() == 2);
}

void test_install_id_survives_restarts() {
  const auto dir = temp_dir("install");
  const std::string path = (dir / "nested" / "install_id.txt").string();
  std::string first, first_session;
  {
    Harness h(tt::Config{.install_id_path = path});
    first = h.client->install_id();
    first_session = h.client->session_id();
    CHECK(h.client->first_start());
    CHECK(UUID::parse(first)->version() == 4);
    CHECK(UUID::parse(first_session)->version() == 7);
  }
  CHECK(std::filesystem::exists(path));
  CHECK(!std::filesystem::exists(path + ".tmp"));
  {
    Harness h(tt::Config{.install_id_path = path});
    CHECK(h.client->install_id() == first);
    CHECK(h.client->session_id() != first_session);
    CHECK(!h.client->first_start());
  }
  // A truncated or edited file isn't somebody's permanent id.
  { std::ofstream(path) << "12345678\n"; }
  {
    Harness h(tt::Config{.install_id_path = path});
    CHECK(h.client->install_id() != "12345678");
    CHECK(UUID::parse(h.client->install_id()).has_value());
    CHECK(h.client->first_start());
  }
  { std::ofstream(path) << first << "  \r\n"; } // trailing whitespace
  {
    Harness h(tt::Config{.install_id_path = path});
    CHECK(h.client->install_id() == first);
  }
  std::filesystem::remove_all(dir);
}

void test_disabled_client_touches_nothing() {
  const auto dir = temp_dir("consent");
  const std::string path = (dir / "install_id.txt").string();
  Harness h(tt::Config{.enabled = false, .install_id_path = path});
  h.client->track("a");
  h.client->track_game_started();
  CHECK(h.client->queued_count() == 0 && h.capture->requests.empty());
  CHECK(h.client->install_id().empty() && h.client->session_id().empty());
  CHECK(!std::filesystem::exists(path)); // no id written before consent

  h.client->set_enabled(true);
  CHECK(std::filesystem::exists(path));
  h.client->track_game_started();
  CHECK(h.capture->requests.size() == 1);
  CHECK(h.event_name(0, 0) == "game_started");
  CHECK(h.last_body()["events"][0]["props"]["first_start"].get<bool>());

  // Refusing later drops what's queued, not just what's sent.
  h.client->track("b");
  h.client->set_enabled(false);
  CHECK(h.client->queued_count() == 0);
  CHECK(h.client->flush()); // nothing queued, nothing to fail
  CHECK(h.capture->requests.size() == 1);
  std::filesystem::remove_all(dir);
}

void test_game_quit_sends_once_with_duration() {
  Harness h;
  h.client->set_quit_props_callback(
      [] { return tt::Props{{"floors", std::int64_t{3}}}; });
  h.client->track_game_started();
  h.now += 90500;
  h.client->track("mid");
  h.client->track_game_quit();
  h.client->track_game_quit(); // every exit path calls it
  CHECK(h.capture->requests.size() == 2);
  CHECK(h.events_in(1) == 2); // the queued event rides along
  const Json quit = h.last_body()["events"][1];
  CHECK(quit["event"].get<std::string>() == "game_quit");
  CHECK(quit["props"]["duration_s"].get<double>() == 90.5);
  CHECK(quit["props"]["floors"].get<std::int64_t>() == 3);
}

void test_oversized_props_shed_event_data_first() {
  tt::Context ctx{.game_id = "g"};
  Json big = Json::object();
  big["blob"] = std::string(2000, 'x');
  const tt::Event with_data{
      .name = "e",
      .ts_ms = 1,
      .props = {{"score", std::int64_t{5}}, {"event_data", tt::prop_json(big)}}};
  CHECK(Json::parse(tt::batch_to_json(ctx, {with_data}))["events"][0]
            ["props"]
                .contains("event_data")); // no limit by default
  const Json trimmed =
      Json::parse(tt::batch_to_json(ctx, {with_data}, 500))["events"][0]
                  ["props"];
  CHECK(!trimmed.contains("event_data"));
  CHECK(trimmed["score"].get<std::int64_t>() == 5);

  const tt::Event flat{.name = "e",
                       .ts_ms = 1,
                       .props = {{"text", tt::prop_str(std::string(2000, 'y'))}}};
  const Json dropped =
      Json::parse(tt::batch_to_json(ctx, {flat}, 500))["events"][0]["props"];
  CHECK(dropped["_dropped"].get<std::string>() == "props_too_large");
}

void test_missing_game_id_or_provider_disables() {
  tt::Client no_provider(tt::Config{.game_id = "g"}, nullptr);
  no_provider.track("a");
  CHECK(!no_provider.enabled() && no_provider.queued_count() == 0);
  tt::Client no_game(tt::Config{}, std::make_unique<tt::NullProvider>());
  no_game.set_enabled(true);
  CHECK(!no_game.enabled());
}

#ifdef AFTERHOURS_TELEMETRY_HAS_HTTPLIB
// A real server on 127.0.0.1, so the sender's bytes get checked where they
// land rather than where they were built.
struct Loopback {
  httplib::Server server;
  std::thread thread;
  std::mutex mutex;
  std::vector<httplib::Request> received;
  std::atomic<int> status{204};
  int port = 0;

  Loopback() {
    server.Post("/collect", [this](const httplib::Request &req,
                                   httplib::Response &res) {
      std::lock_guard<std::mutex> lock(mutex);
      received.push_back(req);
      res.status = status.load();
    });
    port = server.bind_to_any_port("127.0.0.1");
    thread = std::thread([this] { server.listen_after_bind(); });
    server.wait_until_ready();
  }
  ~Loopback() {
    server.stop();
    thread.join();
  }
  std::string url() const {
    return "http://127.0.0.1:" + std::to_string(port) + "/collect";
  }
  std::size_t count() {
    std::lock_guard<std::mutex> lock(mutex);
    return received.size();
  }
};

void test_real_post_to_loopback() {
  Loopback server;
  CHECK(server.port > 0);
  auto provider = tt::make_http_json_provider(
      server.url(), {{"X-Test-Client", "telemetry-test"}});
  CHECK(provider->transport->name() == "httplib");
  std::int64_t now = 1733000000000;
  tt::Client client(tt::Config{.game_id = "testgame",
                               .game_version = "1.0",
                               .max_batch = 2,
                               .now_ms = [&] { return now; }},
                    std::move(provider));
  client.track("one", {{"n", std::int64_t{1}}});
  client.track("two");
  client.track("three");
  CHECK(client.flush());
  CHECK(server.count() == 2);

  std::lock_guard<std::mutex> lock(server.mutex);
  const httplib::Request &req = server.received[0];
  CHECK(req.method == "POST");
  CHECK(req.path == "/collect");
  CHECK(req.get_header_value("Content-Type") == "application/json");
  CHECK(req.get_header_value("X-Test-Client") == "telemetry-test");
  CHECK(req.get_header_value_u64("Content-Length") == req.body.size());
  const Json body = Json::parse(req.body);
  CHECK(body["game"].get<std::string>() == "testgame");
  CHECK(body["events"].size() == 2);
  CHECK(body["events"][0]["event"].get<std::string>() == "one");
  CHECK(body["events"][0]["props"]["n"].get<std::int64_t>() == 1);
  CHECK(UUID::parse(body["install_id"].get<std::string>()).has_value());
  CHECK(UUID::parse(body["session_id"].get<std::string>())->version() == 7);
}

void test_server_error_and_dead_port_keep_the_queue() {
  Loopback server;
  server.status = 500;
  tt::Client client(tt::Config{.game_id = "g", .max_send_attempts = 2},
                    tt::make_http_json_provider(server.url()));
  client.track("a");
  CHECK(!client.flush()); // 500 isn't a hand-off
  CHECK(server.count() == 1 && client.queued_count() == 1);
  server.status = 200;
  CHECK(client.flush());
  CHECK(client.queued_count() == 0 && client.dropped_events() == 0);

  // Nothing listening: a connection failure takes the same path. Bind a
  // port, learn its number, then close it.
  std::string dead_url;
  { Loopback gone; dead_url = gone.url(); }
  tt::Client dead(tt::Config{.game_id = "g"},
                  tt::make_http_json_provider(dead_url));
  dead.track("a");
  CHECK(!dead.flush());
  CHECK(dead.queued_count() == 1);
}

void test_url_parsing() {
  tt::HttpLibTransport::Parts p;
  CHECK(tt::HttpLibTransport::parse_url("https://example.invalid/a/b?x=1", p));
  CHECK(p.https && p.host == "example.invalid" && p.port == 443);
  CHECK(p.path == "/a/b?x=1");
  CHECK(tt::HttpLibTransport::parse_url("http://127.0.0.1:8080", p));
  CHECK(!p.https && p.port == 8080 && p.path == "/");
  CHECK(tt::HttpLibTransport::parse_url("http://[::1]:9000/c", p));
  CHECK(p.host == "::1" && p.port == 9000 && p.path == "/c");
  for (const char *bad : {"", "example.invalid", "ftp://h/x", "http://",
                          "http://h:0/x", "http://h:99999/x", "http://h:8x/",
                          "http://user:pass@h/x", "http://[::1/x"})
    CHECK(!tt::HttpLibTransport::parse_url(bad, p));
  CHECK(tt::HttpLibTransport::is_loopback("127.3.4.5"));
  CHECK(!tt::HttpLibTransport::is_loopback("1270.0.0.1.example.invalid"));

  // Without an OpenSSL build an https endpoint sends nothing and says so.
  // The request never leaves the machine either way: .invalid can't resolve.
#ifndef CPPHTTPLIB_OPENSSL_SUPPORT
  tt::HttpLibTransport transport;
  CHECK(!transport.post(tt::Request{.url = "https://example.invalid/c",
                                    .body = "{}"}));
#endif
}
#endif

int main() {
  printf("=== Telemetry transport tests ===\n\n");
  struct T {
    const char *n;
    void (*f)();
  };
  T tests[] = {
      {"batching_and_json_shape", test_batching_and_json_shape},
      {"typed_props_keep_their_types", test_typed_props_keep_their_types},
      {"bad_utf8_costs_one_prop_not_the_batch",
       test_bad_utf8_costs_one_prop_not_the_batch},
      {"failure_keeps_the_batch_and_backs_off",
       test_failure_keeps_the_batch_and_backs_off},
      {"attempts_run_out_and_the_queue_moves_on",
       test_attempts_run_out_and_the_queue_moves_on},
      {"queue_cap_drops_the_oldest", test_queue_cap_drops_the_oldest},
      {"update_flushes_on_interval_or_a_full_batch",
       test_update_flushes_on_interval_or_a_full_batch},
      {"install_id_survives_restarts", test_install_id_survives_restarts},
      {"disabled_client_touches_nothing", test_disabled_client_touches_nothing},
      {"game_quit_sends_once_with_duration",
       test_game_quit_sends_once_with_duration},
      {"oversized_props_shed_event_data_first",
       test_oversized_props_shed_event_data_first},
      {"missing_game_id_or_provider_disables",
       test_missing_game_id_or_provider_disables},
#ifdef AFTERHOURS_TELEMETRY_HAS_HTTPLIB
      {"real_post_to_loopback", test_real_post_to_loopback},
      {"server_error_and_dead_port_keep_the_queue",
       test_server_error_and_dead_port_keep_the_queue},
      {"url_parsing", test_url_parsing},
#endif
  };
  for (auto &t : tests) {
    printf("  Running: %s\n", t.n);
    t.f();
  }
#ifndef AFTERHOURS_TELEMETRY_HAS_HTTPLIB
  printf("  SKIP: httplib.h not on the include path, no loopback checks\n");
#endif
  printf("\n%d/%d checks passed\n", tests_passed, tests_run);
  if (tests_passed != tests_run) {
    printf("FAILURES: %d\n", tests_run - tests_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
