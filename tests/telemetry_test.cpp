// Telemetry against a fake transport and a fake clock. No socket, no
// sleep that matters, and no endpoint that exists: the client is the thing
// under test, and the network is a script of answers.
#define AFTER_HOURS_USE_NONE 1

#include <afterhours/src/plugins/e2e_testing/telemetry_commands.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <string>
#include <vector>

using namespace afterhours;
namespace fs = std::filesystem;

static int checks = 0;
static int failures = 0;

static void check(bool condition, const char *what) {
  ++checks;
  if (!condition) {
    ++failures;
    std::printf("  FAIL: %s\n", what);
  }
}

static bool contains(const std::string &text, const std::string &needle) {
  return text.find(needle) != std::string::npos;
}

struct TempDir {
  fs::path path;
  explicit TempDir(const char *label) {
    static int counter = 0;
    const auto stamp = std::chrono::steady_clock::now()
                           .time_since_epoch()
                           .count();
    path = fs::temp_directory_path() /
           ("afterhours-telemetry-" + std::string(label) + "-" +
            std::to_string(stamp) + "-" + std::to_string(++counter));
    fs::remove_all(path);
  }
  ~TempDir() {
    std::error_code error;
    fs::remove_all(path, error);
  }
};

struct FakeState {
  struct Request {
    std::string endpoint;
    std::string body;
    std::string content_type;
    int timeout_ms = 0;
  };
  std::mutex mutex;
  std::condition_variable changed;
  std::vector<Request> requests;
  std::vector<TelemetryPostResult> script;
  TelemetryPostResult fallback = TelemetryPostResult::success();
  bool block_first = false;
  bool entered = false;
  bool released = false;

  std::size_t count() {
    std::lock_guard lock(mutex);
    return requests.size();
  }
  void wait_for_requests(std::size_t wanted) {
    std::unique_lock lock(mutex);
    changed.wait_for(lock, std::chrono::seconds(5),
                     [&] { return requests.size() >= wanted || entered; });
  }
};

struct FakeTransport : TelemetryTransport {
  std::shared_ptr<FakeState> state;
  explicit FakeTransport(std::shared_ptr<FakeState> value)
      : state(std::move(value)) {}
  TelemetryPostResult post(const std::string &endpoint,
                           const std::string &body,
                           const std::string &content_type,
                           int timeout_ms) override {
    std::unique_lock lock(state->mutex);
    state->requests.push_back({endpoint, body, content_type, timeout_ms});
    state->entered = true;
    state->changed.notify_all();
    if (state->block_first && state->requests.size() == 1)
      state->changed.wait(lock, [&] { return state->released; });
    if (!state->script.empty()) {
      const auto result = state->script.front();
      state->script.erase(state->script.begin());
      return result;
    }
    return state->fallback;
  }
  std::string_view name() const override { return "fake"; }
};

struct Harness {
  std::shared_ptr<FakeState> fake = std::make_shared<FakeState>();
  std::shared_ptr<std::atomic<std::int64_t>> time =
      std::make_shared<std::atomic<std::int64_t>>(1000000);
  telemetry::Config config;

  Harness() {
    config.endpoint = "https://telemetry.example.invalid/v1/events";
    config.consent = TelemetryConsent::Allowed;
    config.background_flush = false;
    config.game_version = "1.2.3";
    config.platform = "test";
    auto clock = time;
    config.clock = [clock] { return clock->load(); };
  }
  std::unique_ptr<TelemetryClient> client() {
    return std::make_unique<TelemetryClient>(
        config, std::make_unique<FakeTransport>(fake));
  }
  void advance(std::int64_t ms) { time->fetch_add(ms); }
};

static void test_uuid() {
  const auto minted = telemetry_uuid::generate_v4(
      [](std::uint8_t *bytes, std::size_t size) {
        for (std::size_t i = 0; i < size; ++i) bytes[i] = 0xff;
        return true;
      });
  check(minted && *minted == "ffffffff-ffff-4fff-bfff-ffffffffffff",
        "entropy becomes a version 4, variant 1 UUID");
  check(!telemetry_uuid::generate_v4(
             [](std::uint8_t *, std::size_t) { return false; }),
        "failed entropy mints nothing");
  check(telemetry_uuid::is_v4(*minted), "minted UUID validates");
  check(!telemetry_uuid::is_v4("ffffffff-ffff-1fff-bfff-ffffffffffff"),
        "a time-based UUID isn't accepted as anonymous");
  check(!telemetry_uuid::is_v4("not a uuid"), "junk isn't a UUID");
  const auto a = telemetry_uuid::generate_v4();
  const auto b = telemetry_uuid::generate_v4();
  check(a && b && *a != *b, "the system source gives distinct UUIDs");

  check(telemetry_result_for_status(204).outcome ==
            TelemetryPostOutcome::Success,
        "2xx succeeds");
  check(telemetry_result_for_status(503).outcome ==
                TelemetryPostOutcome::Retryable &&
            telemetry_result_for_status(429).outcome ==
                TelemetryPostOutcome::Retryable &&
            telemetry_result_for_status(0).outcome ==
                TelemetryPostOutcome::Retryable,
        "5xx, 429 and no answer retry");
  check(telemetry_result_for_status(400).outcome ==
                TelemetryPostOutcome::Permanent &&
            telemetry_result_for_status(302).outcome ==
                TelemetryPostOutcome::Permanent,
        "other 4xx and unfollowed redirects don't wedge the queue");
  check(telemetry_retry_after_ms(" 30 ") == 30000 &&
            telemetry_retry_after_ms("Wed, 21 Oct 2026 07:28:00 GMT") == 0,
        "Retry-After seconds parse, dates fall back to backoff");
  check(!telemetry_endpoint_usable("") &&
            !telemetry_endpoint_usable("telemetry.example.invalid") &&
            !telemetry_endpoint_usable("https://") &&
            !telemetry_endpoint_usable("file:///tmp/x") &&
            telemetry_endpoint_usable("http://127.0.0.1:8123/events"),
        "only a real http or https endpoint is usable");
}

static void test_consent() {
  TempDir dir("consent");
  Harness h;
  h.config.storage_dir = dir.path;
  h.config.consent = TelemetryConsent::Unset;
  std::string install;
  {
    auto client = h.client();
    check(!client->track("before_prompt"),
          "unset refuses an event instead of buffering it");
    client->flush();
    check(h.fake->count() == 0 && client->status().queued == 0,
          "unset sends and queues nothing");
    check(!fs::exists(dir.path),
          "unset writes nothing, not even a directory");
    check(!client->status().install_id_present,
          "unset mints no identifier");

    client->set_consent(TelemetryConsent::Allowed);
    install = client->install_id();
    check(telemetry_uuid::is_v4(install),
          "allowed mints an anonymous v4 install id");
    check(client->status().first_start, "the minting launch knows it");
    check(client->session_id() != install, "the session has its own id");
    check(client->track("level_finished", {{"level", std::int64_t{3}}}),
          "allowed accepts an event");
    client->flush();
    check(h.fake->count() == 1, "allowed with an endpoint sends");
    check(contains(h.fake->requests[0].body, install),
          "the batch carries the install id");
    check(!contains(h.fake->requests[0].body, "before_prompt"),
          "nothing from before the prompt rides along");
  }
  h.config.consent = TelemetryConsent::Allowed;
  {
    auto client = h.client();
    check(client->install_id() == install,
          "the install id survives a relaunch");
    check(!client->status().first_start, "a relaunch isn't a first start");
  }

  // Denied erases, then refuses.
  {
    auto client = h.client();
    client->track("one");
    client->track("two");
    check(fs::exists(dir.path / "telemetry_spool.txt"),
          "accepted events are spooled before any send");
    const std::string session = client->session_id();
    client->set_consent(TelemetryConsent::Denied);
    check(client->status().queued == 0 &&
              !fs::exists(dir.path / "telemetry_spool.txt"),
          "denied erases the queue and the spool");
    check(!client->track("three"), "denied refuses new events");
    client->flush();
    check(h.fake->count() == 1, "denied sends nothing");
    client->set_consent(TelemetryConsent::Allowed);
    check(client->install_id() == install,
          "allowing again finds the same install");
    check(client->session_id() != session,
          "allowing again starts a fresh session id");
    check(client->status().queued == 0, "erased events don't come back");
  }

  // A spool left by an Allowed launch waits, unsent, under Unset, and a
  // Denied launch deletes it on the way in.
  {
    auto client = h.client();
    client->track("left_over");
  }
  h.config.consent = TelemetryConsent::Unset;
  {
    auto client = h.client();
    check(client->status().queued == 1, "unset can see the old spool");
    check(!client->status().install_id_present,
          "unset still loads no identifier");
    client->flush();
    check(h.fake->count() == 1, "unset won't send the old spool");
  }
  h.config.consent = TelemetryConsent::Denied;
  {
    auto client = h.client();
    check(client->status().queued == 0 &&
              !fs::exists(dir.path / "telemetry_spool.txt"),
          "a denied launch deletes the old spool");
  }
}

static void test_no_endpoint() {
  Harness h;
  h.config.endpoint.clear();
  {
    auto client = h.client();
    check(!client->status().endpoint_configured,
          "there is no default endpoint");
    client->track("queued");
    client->flush();
    check(h.fake->count() == 0 && client->status().queued == 1,
          "no endpoint means events wait, not vanish");
  }
  h.config.endpoint = "not a url";
  {
    auto client = h.client();
    client->track("queued");
    client->flush();
    check(h.fake->count() == 0 && client->status().queued == 1,
          "a malformed endpoint doesn't eat batches");
  }
  h.config.endpoint = "https://telemetry.example.invalid/events";
  {
    TelemetryClient client(h.config,
                           std::unique_ptr<TelemetryTransport>{});
    client.track("queued");
    client.flush();
    check(client.status().queued == 1 && !client.status().transport_ready,
          "no transport means events wait");
  }
  // Entropy failure fails closed.
  h.config.entropy = [](std::uint8_t *, std::size_t) { return false; };
  {
    auto client = h.client();
    check(!client->track("no_identity") &&
              !client->status().install_id_present,
          "no entropy, no identifier, no event");
  }
}

static void test_batching_and_json() {
  Harness h;
  h.config.max_batch = 2;
  h.config.request_timeout_ms = 2500;
  auto client = h.client();
  client->track("first",
                {{"zeta", true},
                 {"alpha", std::string("a\"b\\c\nd\te")},
                 {"count", std::int64_t{-7}},
                 {"ratio", 1.5},
                 {"place", std::string("café")}});
  for (int i = 0; i < 4; ++i) client->track("event_" + std::to_string(i));
  client->flush();
  check(h.fake->count() == 3, "five events at two per batch make three posts");
  const auto &request = h.fake->requests[0];
  check(request.endpoint == h.config.endpoint &&
            request.content_type == "application/json" &&
            request.timeout_ms == 2500,
        "the transport gets the configured endpoint and timeout");
  check(contains(request.body, "\"schema_version\":\"1\"") &&
            contains(request.body, "\"game_version\":\"1.2.3\"") &&
            contains(request.body, "\"platform\":\"test\"") &&
            contains(request.body, "\"ts_ms\":1000000"),
        "the envelope carries version, platform and event time");
  check(contains(request.body, "\"alpha\":\"a\\\"b\\\\c\\nd\\te\"") &&
            contains(request.body, "\"count\":-7") &&
            contains(request.body, "\"ratio\":1.5") &&
            contains(request.body, "\"zeta\":true") &&
            contains(request.body, "café"),
        "typed properties keep their types and escapes");
  check(request.body.find("\"alpha\"") < request.body.find("\"zeta\""),
        "properties are sorted, so a body is reproducible");
  check(!contains(request.body, "example.invalid"),
        "the endpoint doesn't ride in the body");
  check(client->status().sent_batches == 3 &&
            client->status().sent_events == 5 &&
            client->status().queued == 0,
        "counters describe what went out");

  // Due by interval, and due by a full batch.
  client->track("waiting");
  client->pump();
  check(h.fake->count() == 3, "pump before the interval sends nothing");
  h.advance(h.config.flush_interval_ms);
  client->pump();
  check(h.fake->count() == 4, "pump at the interval sends");
  client->track("full_a");
  client->track("full_b");
  client->pump();
  check(h.fake->count() == 5, "a full batch doesn't wait for the interval");
}

static void test_retry_and_restart() {
  TempDir dir("retry");
  Harness h;
  h.config.storage_dir = dir.path;
  h.config.retry_base_ms = 1000;
  h.config.retry_max_ms = 2500;
  h.fake->fallback = TelemetryPostResult::retryable(503);
  std::string install;
  std::string session;
  {
    auto client = h.client();
    install = client->install_id();
    session = client->session_id();
    client->track("offline",
                  {{"note", std::string("tabs\tand\nnewlines %")},
                   {"count", std::int64_t{42}},
                   {"ratio", 0.25},
                   {"done", true}});
    client->flush();
    check(h.fake->count() == 1 && client->status().queued == 1,
          "a retryable failure keeps the batch");
    check(client->status().next_attempt_ms == 1001000,
          "the first retry waits the base delay");
    client->flush();
    check(h.fake->count() == 1, "flushing doesn't override the backoff");
    h.advance(999);
    client->pump();
    check(h.fake->count() == 1, "a pump inside the backoff sends nothing");
    h.advance(1);
    client->pump();
    check(h.fake->count() == 2, "the retry goes out on its deadline");
    check(client->status().consecutive_failures == 2 &&
              client->status().next_attempt_ms == 1001000 + 2000,
          "the delay doubles");
    h.advance(2000);
    client->pump();
    check(client->status().next_attempt_ms == 1003000 + 2500,
          "the delay stops at the cap");
  }
  // The spool, the failure count and the deadline all cross the relaunch.
  h.fake->fallback = TelemetryPostResult::success();
  h.config.game_version = "9.9.9";  // the player updated meanwhile
  {
    auto client = h.client();
    check(client->status().queued == 1 &&
              client->status().consecutive_failures == 3 &&
              client->status().next_attempt_ms == 1005500,
          "a relaunch restores queue, failures and deadline");
    check(client->install_id() == install, "and the install id");
    client->flush();
    check(h.fake->count() == 3, "the restored deadline still holds");
    h.advance(2500);
    client->pump();
    check(h.fake->count() == 4 && client->status().queued == 0,
          "the spooled batch finally goes out");
    check(contains(h.fake->requests.back().body,
                   "\"note\":\"tabs\\tand\\nnewlines %\"") &&
              contains(h.fake->requests.back().body, "\"count\":42") &&
              contains(h.fake->requests.back().body, "\"ratio\":0.25") &&
              contains(h.fake->requests.back().body, "\"done\":true"),
          "property types and awkward bytes survive the spool");
    check(contains(h.fake->requests.back().body, session) &&
              contains(h.fake->requests.back().body,
                       "\"game_version\":\"1.2.3\""),
          "a spooled event keeps its own session and build version");
    check(!fs::exists(dir.path / "telemetry_spool.txt"),
          "a delivered queue leaves no spool behind");
  }

  // Retry-After outranks the client's own cap.
  Harness asked;
  asked.fake->script = {TelemetryPostResult::retryable(429, 60000)};
  auto client = asked.client();
  client->track("slow_down");
  client->flush();
  check(client->status().next_attempt_ms == 1060000,
        "the server's Retry-After wins over backoff");
}

static void test_permanent_and_retry_cap() {
  Harness h;
  h.config.max_batch = 1;
  h.fake->script = {TelemetryPostResult::permanent(400),
                    TelemetryPostResult::success()};
  auto client = h.client();
  client->track("refused");
  client->track("fine");
  client->flush();
  check(h.fake->count() == 2 && client->status().dropped_events == 1 &&
            client->status().sent_events == 1,
        "a permanent refusal drops one batch and carries on");

  Harness capped;
  capped.config.max_retries = 1;
  capped.fake->fallback = TelemetryPostResult::retryable(503);
  auto capped_client = capped.client();
  capped_client->track("doomed");
  capped_client->flush();
  capped.advance(1000);
  capped_client->pump();
  check(capped.fake->count() == 2 && capped_client->status().queued == 0 &&
            capped_client->status().dropped_events == 1,
        "max_retries counts retries after the first attempt");
}

static void test_bounds_and_bad_values() {
  Harness h;
  h.config.max_queue = 3;
  h.config.max_batch = 3;
  auto client = h.client();
  for (int i = 0; i < 5; ++i) client->track("event_" + std::to_string(i));
  check(client->status().queued == 3 &&
            client->status().dropped_events == 2 &&
            client->queued_event_names().front() == "event_2",
        "the queue drops its oldest events first");

  Harness small;
  small.config.max_spool_bytes = 180;
  small.config.max_event_bytes = 160;
  auto small_client = small.client();
  for (int i = 0; i < 6; ++i)
    small_client->track("a_fairly_long_event_" + std::to_string(i));
  check(small_client->status().spool_bytes <= 180 &&
            small_client->status().dropped_events > 0 &&
            small_client->queued_event_names().back() ==
                "a_fairly_long_event_5",
        "the spool stays inside its byte budget");
  check(!small_client->track(std::string(200, 'x')),
        "an event bigger than the budget is refused");
  check(!small_client->track(""),
        "an empty event name is refused");
  check(!small_client->track(
            "nan", {{"value", std::numeric_limits<double>::quiet_NaN()}}),
        "a nonfinite property is refused rather than encoded as junk");
  check(!small_client->track("bytes", {{"value", std::string("\xff\xfe")}}),
        "invalid UTF-8 is refused");
  check(small_client->status().refused_events >= 4,
        "refusals are counted, not silent");

  // Corrupt spool lines cost those lines and nothing else.
  TempDir dir("corrupt");
  Harness stored;
  stored.config.storage_dir = dir.path;
  {
    auto stored_client = stored.client();
    stored_client->track("survivor");
  }
  {
    std::ofstream out(dir.path / "telemetry_spool.txt", std::ios::app);
    out << "garbage\n1\tnot-a-time\tbroken\n1\t5\tbad%zz\n";
  }
  {
    auto stored_client = stored.client();
    check(stored_client->status().queued == 1 &&
              stored_client->status().corrupt_spool_lines == 3,
          "corrupt lines are skipped and counted");
    stored_client->flush();
    check(stored.fake->count() == 1 &&
              contains(stored.fake->requests[0].body, "survivor"),
          "the valid event still goes out");
  }
  // A corrupt install id mints a fresh anonymous one.
  {
    std::ofstream out(dir.path / "telemetry_install_id.txt");
    out << "my-real-name\n";
  }
  {
    auto stored_client = stored.client();
    check(telemetry_uuid::is_v4(stored_client->install_id()),
          "a corrupt install id is replaced, never trusted");
  }
}

static void test_background_and_flight() {
  Harness h;
  h.config.background_flush = true;
  h.config.flush_interval_ms = 600000;
  {
    auto client = h.client();
    client->track("from_the_worker");
    client->flush();
    h.fake->wait_for_requests(1);
    check(h.fake->count() == 1, "the worker owns the network");
    client->shutdown();
    check(client->status().queued == 0,
          "shutdown waits for the attempt in flight");
  }

  // Consent withdrawn mid-request: the batch on the wire can't be called
  // back, but its success mustn't count, clear or resurrect anything.
  TempDir dir("flight");
  Harness blocked;
  blocked.config.storage_dir = dir.path;
  blocked.config.background_flush = true;
  blocked.fake->block_first = true;
  {
    auto client = blocked.client();
    client->track("on_the_wire");
    client->flush();
    blocked.fake->wait_for_requests(1);
    check(client->status().in_flight, "the fake is holding the request");
    client->set_consent(TelemetryConsent::Denied);
    check(client->status().queued == 0, "denied clears at once");
    {
      std::lock_guard lock(blocked.fake->mutex);
      blocked.fake->released = true;
    }
    blocked.fake->changed.notify_all();
    client->shutdown();
    check(client->status().queued == 0 &&
              client->status().sent_batches == 0 &&
              !fs::exists(dir.path / "telemetry_spool.txt"),
          "the late answer changes nothing");
  }
}

struct CountingProvider : TelemetryProvider {
  std::vector<TelemetryFields> requests;
  bool send_get(const std::string &, const TelemetryFields &query) override {
    requests.push_back(query);
    return true;
  }
};

static void test_legacy_get() {
  Harness h;
  h.config.consent = TelemetryConsent::Unset;
  auto provider = std::make_unique<CountingProvider>();
  auto *counting = provider.get();
  TelemetryClient client(h.config,
                         std::unique_ptr<TelemetryProvider>(std::move(provider)));
  check(!client.track("before"), "the GET provider obeys consent too");
  client.set_consent(TelemetryConsent::Allowed);
  client.track("legacy", {{"count", std::int64_t{2}}});
  client.flush();
  check(counting->requests.size() == 1 &&
            counting->requests[0].at("event") == "legacy" &&
            counting->requests[0].at("count") == "2" &&
            telemetry_uuid::is_v4(counting->requests[0].at("install_id")),
        "the old provider still gets one query per event");
}

static testing::PendingE2ECommand
run_command(const char *name, std::vector<std::string> args = {}) {
  EntityCollection coll;
  Entity &entity = coll.createEntity();
  testing::PendingE2ECommand cmd;
  cmd.name = name;
  cmd.args = std::move(args);
  testing::telemetry_commands::HandleTelemetryCommands{}.for_each_with(
      entity, cmd, 0.f);
  // A retry hasn't passed, whatever succeeded() says before consumption.
  if (cmd.is_retry()) cmd.fail(cmd.last_mismatch);
  return cmd;
}

static void test_plugin_and_e2e() {
  namespace commands = testing::telemetry_commands;
  commands::reset_capture_for_testing();
  Harness h;
  h.config.consent = TelemetryConsent::Unset;
  EntityCollection coll;
  EntityHelper::ScopedCollection scope(coll);
  SystemManager sm;
  PluginContext ctx(sm, coll);
  TelemetryPlugin plugin;
  plugin.config = h.config;
  auto fake = h.fake;
  plugin.transport_factory = [fake] {
    return std::make_unique<FakeTransport>(fake);
  };
  ctx.use(plugin);
  check(coll.has_singleton<telemetry::ProvidesTelemetry>(),
        "the plugin installs its singleton");
  check(run_command("expect_telemetry_consent", {"unset"}).succeeded(),
        "scripts can inspect consent before capturing");
  check(run_command("expect_telemetry_install_id", {"absent"}).succeeded() &&
            run_command("expect_telemetry_endpoint", {"configured"})
                .succeeded(),
        "identity and endpoint checks don't reveal either value");
  check(!run_command("telemetry_track", {"sneaky"}).succeeded() &&
            !run_command("telemetry_set_consent", {"allowed"}).succeeded() &&
            !run_command("telemetry_flush").succeeded(),
        "commands that change things refuse before capture");

  check(run_command("telemetry_capture", {"success"}).succeeded(),
        "capture swaps in the in-memory transport");
  run_command("telemetry_track", {"before_prompt"});
  check(run_command("expect_telemetry_queued", {"0"}).succeeded(),
        "unset refuses scripted events too");
  run_command("telemetry_set_consent", {"allowed"});
  run_command("telemetry_track", {"level_finished", "level=3"});
  run_command("telemetry_track", {"level_finished", "level=4"});
  check(run_command("expect_telemetry_queued", {"2"}).is_consumed() &&
            run_command("expect_telemetry_queued_event", {"level_finished"})
                .succeeded(),
        "the queue is inspectable by count and name");
  run_command("telemetry_flush");
  check(run_command("expect_telemetry_batches", {"1"}).succeeded() &&
            run_command("expect_telemetry_sent_count",
                        {"level_finished", "2"})
                .succeeded() &&
            run_command("expect_telemetry_counter", {"sent_events", "2"})
                .succeeded() &&
            run_command("telemetry_status").succeeded(),
        "captured batches answer event and counter checks");
  check(h.fake->count() == 0,
        "the real transport never saw a request");

  {
    EntityCollection raw;
    Entity &raw_entity = raw.createEntity();
    testing::PendingE2ECommand mismatch;
    mismatch.name = "expect_telemetry_queued";
    mismatch.args = {"9"};
    testing::telemetry_commands::HandleTelemetryCommands{}.for_each_with(
        raw_entity, mismatch, 0.f);
    check(mismatch.is_retry() && contains(mismatch.last_mismatch, "9"),
          "a mismatch retries with the numbers, not a bare failure");
  }
  check(!run_command("expect_telemetry_queued", {"2x"}).succeeded() &&
            !run_command("telemetry_set_consent", {"maybe"}).succeeded() &&
            !run_command("telemetry_track", {"x", "no-equals"}).succeeded(),
        "malformed commands fail at once");

  // Denied through the script, including the spool the capture left alone.
  run_command("telemetry_track", {"doomed"});
  run_command("telemetry_set_consent", {"denied"});
  check(run_command("expect_telemetry_queued", {"0"}).succeeded() &&
            run_command("expect_telemetry_no_queued_event", {"doomed"})
                .succeeded(),
        "scripted denied drops the queue");

  // Registration through a SystemManager, the way a game does it.
  commands::register_telemetry_commands(sm);
  Entity &entity = coll.createEntity();
  auto &cmd = entity.addComponent<testing::PendingE2ECommand>();
  cmd.name = "expect_telemetry_consent";
  cmd.args = {"denied"};
  EntityHelper::merge_entity_arrays();
  sm.tick(coll.get_entities_for_mod(), 0.f);
  check(cmd.is_consumed() && cmd.succeeded(),
        "registered commands run through the system manager");
  auto &state = coll.get_singleton_cmp_enforce<telemetry::ProvidesTelemetry>();
  check(state.config.consent == TelemetryConsent::Denied,
        "the singleton mirrors the client");
  telemetry::shutdown();
  commands::reset_capture_for_testing();
}

static void test_web_hooks_without_a_browser() {
  Harness h;
  EntityCollection coll;
  EntityHelper::ScopedCollection scope(coll);
  telemetry::init(h.config, std::make_unique<FakeTransport>(h.fake));
  int exits = 0;
  int resumes = 0;
  telemetry::set_web_lifecycle(
      {.on_exit =
           [&] {
             ++exits;
             telemetry::track_event("game_chose_this_name");
           },
       .on_resume = [&] { ++resumes; }});
  telemetry::track_event("pending");
  telemetry::web_visibility_hidden();
  check(h.fake->count() == 1, "visibility hidden flushes");
  telemetry::web_pagehide();
  check(exits == 1 && h.fake->count() == 2 &&
            contains(h.fake->requests.back().body, "game_chose_this_name"),
        "pagehide lets the game name its exit event, then flushes");
  telemetry::web_pageshow();
  check(resumes == 1, "pageshow reaches the game");
  telemetry::shutdown();
}

int main() {
  test_uuid();
  test_consent();
  test_no_endpoint();
  test_batching_and_json();
  test_retry_and_restart();
  test_permanent_and_retry_cap();
  test_bounds_and_bad_values();
  test_background_and_flight();
  test_legacy_get();
  test_plugin_and_e2e();
  test_web_hooks_without_a_browser();
  if (failures == 0) std::printf("All %d checks passed\n", checks);
  return failures == 0 ? 0 : 1;
}
