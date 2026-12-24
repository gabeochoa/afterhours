#pragma once

// Batched telemetry POSTed as JSON: Client queues and retries, Provider owns
// the wire format, Transport posts bytes. Post-only; true means handed off.
// HTTPS: web uses fetch; desktop defines AFTERHOURS_TELEMETRY_HTTPS, includes
// this before telemetry.h, and links ssl/crypto (macOS: + CoreFoundation,
// Security). Without TLS, https logs and returns false.
// enabled=false reads and mints no ids until set_enabled(true).
// No endpoint or key is baked in. Targets must compile vendor/yyjson/yyjson.c.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#else
#include <filesystem>
#endif

#include "../logging.h"
#include "../warn_once.h"
#include "json.h"
#include "ui/text_units.h"
#include "uuid.h"

#ifndef __EMSCRIPTEN__
#if defined(AFTERHOURS_TELEMETRY_HTTPS) && defined(CPPHTTPLIB_HTTPLIB_H) && \
    !defined(CPPHTTPLIB_OPENSSL_SUPPORT)
#error "AFTERHOURS_TELEMETRY_HTTPS, but httplib.h was already included without OpenSSL (telemetry.h does that). Include telemetry_transport.h first, or define CPPHTTPLIB_OPENSSL_SUPPORT before either header."
#endif
#if __has_include("httplib.h")
#ifdef AFTERHOURS_TELEMETRY_HTTPS
#ifndef CPPHTTPLIB_OPENSSL_SUPPORT
#define CPPHTTPLIB_OPENSSL_SUPPORT
#endif
#endif
#include "httplib.h"
#define AFTERHOURS_TELEMETRY_HAS_HTTPLIB 1
#endif
#endif

namespace afterhours::telemetry_transport {

// A bare const char* would pick bool, so strings go through prop_str.
using PropValue = std::variant<std::string, std::int64_t, double, bool, Json>;
using Props = std::map<std::string, PropValue>;

inline PropValue prop_str(std::string_view v) { return std::string(v); }

struct Event {
  std::string name;
  std::int64_t ts_ms = 0;
  Props props;
};

struct Context {
  std::string game_id;
  std::string game_version;
  std::string build_id;
  std::string platform;
  std::string install_id;
  std::string session_id;
};

struct Request {
  std::string url;
  std::string body;
  std::string content_type = "application/json";
  std::vector<std::pair<std::string, std::string>> headers;
};

// True means handed off; web fetch cannot report delivery.
struct Transport {
  virtual ~Transport() = default;
  virtual bool post(const Request &request) = 0;
  [[nodiscard]] virtual std::string_view name() const { return "transport"; }
};

struct Provider {
  virtual ~Provider() = default;
  virtual bool send_batch(const Context &ctx,
                          const std::vector<Event> &events) = 0;
  [[nodiscard]] virtual std::string_view name() const { return "provider"; }
};

namespace detail {

inline std::int64_t system_now_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(system_clock::now().time_since_epoch())
      .count();
}

inline std::string detect_platform() {
#if defined(__EMSCRIPTEN__)
  return "web";
#elif defined(__APPLE__)
  return "macos";
#elif defined(_WIN32)
  return "windows";
#elif defined(__linux__)
  return "linux";
#else
  return "unknown";
#endif
}

// yyjson refuses invalid UTF-8, so every string is sanitized first.
using ui::sanitize_utf8;

inline Json prop_to_json(const PropValue &v) {
  if (const auto *j = std::get_if<Json>(&v)) {
    // Bad caller JSON costs this prop, not the batch.
    try {
      (void)j->dump();
    } catch (const JsonError &) {
      return Json(nullptr);
    }
    return *j;
  }
  if (const auto *s = std::get_if<std::string>(&v))
    return Json(sanitize_utf8(*s));
  if (const auto *i = std::get_if<std::int64_t>(&v))
    return Json(*i);
  if (const auto *b = std::get_if<bool>(&v))
    return Json(*b);
  const double d = std::get<double>(v);
  // JSON has no NaN or infinity; null, not a fake 0.0.
  return std::isfinite(d) ? Json(d) : Json(nullptr);
}

inline Json props_to_json(const Props &props, bool skip_event_data) {
  Json out = Json::object();
  for (const auto &[k, v] : props) {
    if (skip_event_data && k == "event_data")
      continue;
    out[sanitize_utf8(k)] = prop_to_json(v);
  }
  return out;
}

}

// Wire shape: {game, game_version, build, platform, install_id, session_id,
// events:[{event, ts, props}]}. Over max_event_props_bytes (0 = no limit),
// event_data goes first, then props become {"_dropped":"props_too_large"}.
inline std::string batch_to_json(const Context &ctx,
                                 const std::vector<Event> &events,
                                 std::size_t max_event_props_bytes = 0) {
  Json root = Json::object();
  root["game"] = detail::sanitize_utf8(ctx.game_id);
  root["game_version"] = detail::sanitize_utf8(ctx.game_version);
  root["build"] = detail::sanitize_utf8(ctx.build_id);
  root["platform"] = detail::sanitize_utf8(ctx.platform);
  root["install_id"] = ctx.install_id;
  root["session_id"] = ctx.session_id;
  Json list = Json::array();
  for (const auto &e : events) {
    Json props = detail::props_to_json(e.props, false);
    if (max_event_props_bytes != 0 &&
        props.dump().size() > max_event_props_bytes) {
      props = detail::props_to_json(e.props, true);
      if (props.dump().size() > max_event_props_bytes) {
        props = Json::object();
        props["_dropped"] = "props_too_large";
      }
    }
    Json item = Json::object();
    item["event"] = detail::sanitize_utf8(e.name);
    item["ts"] = e.ts_ms;
    item["props"] = props;
    list.push_back(item);
  }
  root["events"] = list;
  return root.dump();
}
// Desktop fallback when httplib is not on the include path.
struct LogTransport : Transport {
  bool post(const Request &request) override {
    std::fprintf(stderr, "[telemetry] POST %s\n%s\n", request.url.c_str(),
                 request.body.c_str());
    return true;
  }
  [[nodiscard]] std::string_view name() const override { return "log"; }
};

// Flip `result` to stand in for a down backend.
struct CaptureTransport : Transport {
  std::vector<Request> requests;
  bool result = true;
  bool post(const Request &request) override {
    requests.push_back(request);
    return result;
  }
  [[nodiscard]] std::string_view name() const override { return "capture"; }
};

#ifdef __EMSCRIPTEN__
struct FetchTransport : Transport {
  // EM_ASM takes scalars; split out so the web-sim test gives JS these bytes.
  static std::string headers_json(const Request &request) {
    Json headers = Json::object();
    headers["Content-Type"] = request.content_type;
    for (const auto &[k, v] : request.headers)
      headers[k] = v;
    return headers.dump();
  }

  bool post(const Request &request) override {
    const std::string headers = headers_json(request);
    EM_ASM(
        {
          try {
            fetch(UTF8ToString($0), {
              method: "POST",
              headers: JSON.parse(UTF8ToString($2)),
              body: UTF8ToString($1),
              keepalive: true
            }).catch(function() {});
          } catch (e) {}
        },
        request.url.c_str(), request.body.c_str(), headers.c_str());
    return true; // handed to fetch; delivery is fire-and-forget
  }
  [[nodiscard]] std::string_view name() const override { return "fetch"; }
};
#elif defined(AFTERHOURS_TELEMETRY_HAS_HTTPLIB)
struct HttpLibTransport : Transport {
  int connect_timeout_s = 3;
  int read_timeout_s = 3;
  int write_timeout_s = 3;

  struct Parts {
    bool https = false;
    std::string host;
    int port = 80;
    std::string path = "/";
  };

  static bool parse_url(std::string_view url, Parts &out) {
    std::string_view rest;
    if (url.starts_with("https://")) {
      out.https = true;
      out.port = 443;
      rest = url.substr(8);
    } else if (url.starts_with("http://")) {
      out.https = false;
      out.port = 80;
      rest = url.substr(7);
    } else {
      return false;
    }
    const std::size_t slash = rest.find('/');
    std::string_view host_port =
        slash == std::string_view::npos ? rest : rest.substr(0, slash);
    out.path = slash == std::string_view::npos
                   ? "/"
                   : std::string(rest.substr(slash));
    if (host_port.empty())
      return false;
    // Refuse credentials in a URL that may be logged.
    if (host_port.find('@') != std::string_view::npos)
      return false;

    std::string_view port_text;
    if (host_port.starts_with("[")) { // [::1]:8080
      const std::size_t close = host_port.find(']');
      if (close == std::string_view::npos)
        return false;
      out.host = std::string(host_port.substr(1, close - 1));
      if (close + 1 < host_port.size()) {
        if (host_port[close + 1] != ':')
          return false;
        port_text = host_port.substr(close + 2);
      }
    } else {
      const std::size_t colon = host_port.find(':');
      out.host = std::string(host_port.substr(0, colon));
      if (colon != std::string_view::npos)
        port_text = host_port.substr(colon + 1);
    }
    if (out.host.empty())
      return false;
    if (port_text.empty())
      return true;
    int port = 0;
    for (char c : port_text) {
      if (c < '0' || c > '9')
        return false;
      port = port * 10 + (c - '0');
      if (port > 65535)
        return false;
    }
    if (port <= 0)
      return false;
    out.port = port;
    return true;
  }

  static bool is_loopback(std::string_view host) {
    return host == "localhost" || host == "::1" || host.starts_with("127.");
  }

  bool post(const Request &request) override {
    Parts p;
    if (!parse_url(request.url, p)) {
      log_warn("telemetry(http): unsupported url (host not logged)");
      return false;
    }
    if (!p.https && !is_loopback(p.host))
      warn_once(p.host,
                "telemetry(http): posting to {} over plain http; ids and "
                "events are readable in transit",
                p.host);
    httplib::Headers headers;
    for (const auto &[k, v] : request.headers)
      headers.emplace(k, v);

    auto check = [&](const httplib::Result &res) {
      if (!res) {
        log_warn("telemetry(http): request failed host={} port={} path={} "
                 "err={}",
                 p.host, p.port, p.path, httplib::to_string(res.error()));
        return false;
      }
      if (res->status >= 200 && res->status < 300)
        return true;
      log_warn("telemetry(http): status={} host={} path={}", res->status,
               p.host, p.path);
      return false;
    };

    auto send = [&](auto &cli) {
      cli.set_connection_timeout(connect_timeout_s, 0);
      cli.set_read_timeout(read_timeout_s, 0);
      cli.set_write_timeout(write_timeout_s, 0);
      return check(cli.Post(p.path, headers, request.body, request.content_type));
    };
    if (p.https) {
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
      httplib::SSLClient cli(p.host, p.port);
      return send(cli);
#else
      warn_once(p.host,
                "telemetry(http): https endpoint {} needs a TLS sender. "
                "Define AFTERHOURS_TELEMETRY_HTTPS before including "
                "telemetry_transport.h and link ssl/crypto (plus "
                "CoreFoundation and Security on macOS), or implement "
                "telemetry_transport::Transport over your platform's HTTP "
                "stack. Nothing was sent.",
                p.host);
      return false;
#endif
    }
    httplib::Client cli(p.host, p.port);
    return send(cli);
  }
  [[nodiscard]] std::string_view name() const override { return "httplib"; }
};
#endif
struct HttpJsonProvider : Provider {
  std::string endpoint;
  std::unique_ptr<Transport> transport;
  std::vector<std::pair<std::string, std::string>> headers;
  std::size_t max_event_props_bytes = 0;

  HttpJsonProvider(std::string endpoint_in,
                   std::unique_ptr<Transport> transport_in)
      : endpoint(std::move(endpoint_in)),
        transport(std::move(transport_in)) {}

  bool send_batch(const Context &ctx,
                  const std::vector<Event> &events) override {
    if (!transport || endpoint.empty() || events.empty())
      return false;
    return transport->post(Request{
        .url = endpoint,
        .body = batch_to_json(ctx, events, max_event_props_bytes),
        .content_type = "application/json",
        .headers = headers,
    });
  }
  [[nodiscard]] std::string_view name() const override { return "http-json"; }
};

// Counts and discards; no network, no console output.
struct NullProvider : Provider {
  std::uint64_t batches = 0;
  std::uint64_t events = 0;
  bool send_batch(const Context &, const std::vector<Event> &evs) override {
    batches++;
    events += evs.size();
    return true;
  }
  [[nodiscard]] std::string_view name() const override { return "null"; }
};

inline std::unique_ptr<HttpJsonProvider> make_http_json_provider(
    std::string endpoint,
    std::vector<std::pair<std::string, std::string>> headers = {}) {
  std::unique_ptr<Transport> transport;
#ifdef __EMSCRIPTEN__
  transport = std::make_unique<FetchTransport>();
#elif defined(AFTERHOURS_TELEMETRY_HAS_HTTPLIB)
  transport = std::make_unique<HttpLibTransport>();
#else
  transport = std::make_unique<LogTransport>();
#endif
  auto provider =
      std::make_unique<HttpJsonProvider>(std::move(endpoint),
                                         std::move(transport));
  provider->headers = std::move(headers);
  return provider;
}
struct Config {
  bool enabled = true;
  std::string game_id; // required
  std::string game_version;
  std::string build_id;
  std::string platform;       // empty = detected
  std::size_t max_queue = 256; // oldest events go first past this
  std::size_t max_batch = 50;  // events per post
  float flush_interval_s = 30.f;
  int max_send_attempts = 4;
  std::int64_t retry_base_ms = 1000; // doubles per consecutive failure
  std::int64_t retry_max_ms = 60000;
  // Desktop install-id file; empty = per-launch id. Web uses storage_key.
  std::string install_id_path;
  std::string storage_key; // web; empty = game_id + "_install_id"
  std::string install_id_override; // tests
  std::string session_id_override; // tests
  std::function<std::int64_t()> now_ms; // tests; empty = wall clock
};

namespace detail {

#ifdef __EMSCRIPTEN__
inline std::string local_storage_get(const std::string &key) {
  char buf[512] = {};
  EM_ASM(
      {
        try {
          var s = localStorage.getItem(UTF8ToString($1)) || "";
          stringToUTF8(s, $0, 512);
        } catch (e) {}
      },
      buf, key.c_str());
  return std::string(buf);
}
#endif

inline std::string load_or_create_install_id(const Config &cfg,
                                             bool &first_start) {
  first_start = false;
  if (!cfg.install_id_override.empty())
    return cfg.install_id_override;

  // Only a parseable RFC 9562 id is trusted.
  auto usable = [](const std::string &text) {
    const auto parsed = UUID::parse(text);
    return parsed.has_value() && parsed->is_rfc9562();
  };

#ifdef __EMSCRIPTEN__
  const std::string existing = local_storage_get(cfg.storage_key);
  if (usable(existing))
    return existing;
  const std::string id = uuid::generate_v4().to_string();
  EM_ASM(
      {
        try { localStorage.setItem(UTF8ToString($0), UTF8ToString($1)); }
        catch (e) {}
      },
      cfg.storage_key.c_str(), id.c_str());
  first_start = true;
  return id;
#else
  if (!cfg.install_id_path.empty()) {
    if (std::FILE *f = std::fopen(cfg.install_id_path.c_str(), "r")) {
      char buf[128] = {};
      const bool ok = std::fgets(buf, sizeof(buf), f) != nullptr;
      std::fclose(f);
      std::string id(buf);
      while (!id.empty() && (id.back() == '\n' || id.back() == '\r' ||
                             id.back() == ' ' || id.back() == '\t'))
        id.pop_back();
      if (ok && usable(id))
        return id;
    }
  }
  const std::string id = uuid::generate_v4().to_string();
  first_start = true;
  if (cfg.install_id_path.empty())
    return id;
  std::error_code ec;
  const std::filesystem::path parent =
      std::filesystem::path(cfg.install_id_path).parent_path();
  if (!parent.empty())
    std::filesystem::create_directories(parent, ec);
  // Rename over it: a crash leaves the old file, never half an id.
  const std::string tmp = cfg.install_id_path + ".tmp";
  if (std::FILE *f = std::fopen(tmp.c_str(), "w")) {
    std::fprintf(f, "%s\n", id.c_str());
    std::fclose(f);
    std::filesystem::rename(tmp, cfg.install_id_path, ec);
    if (ec)
      std::filesystem::remove(tmp, ec);
  } else {
    log_warn("telemetry: can't persist install id at {}; this launch will "
             "look like a new player next time too",
             cfg.install_id_path);
  }
  return id;
#endif
}

}

// Game-owned, no singleton. Tick update(dt), or call flush() where it suits.
class Client {
public:
  Client(Config cfg, std::unique_ptr<Provider> provider)
      : cfg_(std::move(cfg)), provider_(std::move(provider)) {
    if (cfg_.platform.empty())
      cfg_.platform = detail::detect_platform();
    if (cfg_.storage_key.empty())
      cfg_.storage_key = cfg_.game_id + "_install_id";
    if (cfg_.max_batch == 0)
      cfg_.max_batch = 50;
    if (cfg_.max_send_attempts < 1)
      cfg_.max_send_attempts = 1;
    if (cfg_.game_id.empty() || !provider_) {
      log_warn("telemetry: disabled (missing game_id or provider)");
      cfg_.enabled = false;
    }
    if (cfg_.enabled)
      mint_ids();
  }

  Client(const Client &) = delete;
  Client &operator=(const Client &) = delete;

  // Turning consent off also drops the queue.
  void set_enabled(bool enabled) {
    if (!enabled) {
      cfg_.enabled = false;
      queue_.clear();
      return;
    }
    if (cfg_.game_id.empty() || !provider_) {
      log_warn("telemetry: can't enable (missing game_id or provider)");
      return;
    }
    cfg_.enabled = true;
    mint_ids();
  }

  [[nodiscard]] bool enabled() const { return cfg_.enabled && provider_; }
  [[nodiscard]] const std::string &install_id() const { return install_; }
  [[nodiscard]] const std::string &session_id() const { return session_; }
  [[nodiscard]] bool first_start() const { return first_start_; }
  [[nodiscard]] std::size_t queued_count() const { return queue_.size(); }
  [[nodiscard]] std::uint64_t dropped_events() const { return dropped_; }
  [[nodiscard]] std::uint64_t sent_batches() const { return sent_batches_; }
  [[nodiscard]] std::uint64_t sent_events() const { return sent_events_; }
  [[nodiscard]] std::int64_t retry_at_ms() const { return retry_at_; }

  [[nodiscard]] Context context() const {
    return Context{.game_id = cfg_.game_id,
                   .game_version = cfg_.game_version,
                   .build_id = cfg_.build_id,
                   .platform = cfg_.platform,
                   .install_id = install_,
                   .session_id = session_};
  }

  void track(std::string_view event_name, Props props = {}) {
    if (!enabled() || event_name.empty())
      return;
    while (queue_.size() >= cfg_.max_queue && !queue_.empty()) {
      queue_.pop_front();
      dropped_++;
    }
    if (queue_.size() >= cfg_.max_queue) { // max_queue == 0
      dropped_++;
      return;
    }
    queue_.push_back(Queued{
        .event = Event{.name = std::string(event_name),
                       .ts_ms = now(),
                       .props = std::move(props)},
        .attempts = 0});
  }

  // Nested data rides in props["event_data"].
  void track(std::string_view event_name, Props props, Json event_data) {
    if (!event_data.is_null())
      props["event_data"] = std::move(event_data);
    track(event_name, std::move(props));
  }

  void track_game_started() {
    if (!enabled())
      return;
    if (started_ms_ == 0)
      started_ms_ = now();
    track("game_started", {{"game_version", prop_str(cfg_.game_version)},
                           {"first_start", first_start_}});
    flush();
  }

  void set_quit_props_callback(std::function<Props()> callback) {
    quit_props_ = std::move(callback);
  }

  // At most once, so call it from every exit path you've got.
  void track_game_quit() {
    if (!enabled() || quit_sent_)
      return;
    quit_sent_ = true;
    Props props = quit_props_ ? quit_props_() : Props{};
    const double duration_s =
        started_ms_ > 0 ? static_cast<double>(now() - started_ms_) / 1000.0
                        : 0.0;
    props["duration_s"] = std::round(duration_s * 100.0) / 100.0;
    track("game_quit", std::move(props));
    flush();
  }
  // A page restored from the back/forward cache is a live session again.
  void rearm_quit() { quit_sent_ = false; }

  // Explicit flush ignores backoff and stops at the first failed batch.
  bool flush() {
    if (!enabled())
      return queue_.empty();
    flush_timer_ = 0.f;
    while (!queue_.empty()) {
      const std::size_t n = std::min(cfg_.max_batch, queue_.size());
      std::vector<Event> batch;
      batch.reserve(n);
      for (std::size_t i = 0; i < n; i++)
        batch.push_back(queue_[i].event);

      if (provider_->send_batch(context(), batch)) {
        queue_.erase(queue_.begin(),
                     queue_.begin() + static_cast<long>(n));
        sent_batches_++;
        sent_events_ += n;
        consecutive_failures_ = 0;
        retry_at_ = 0;
        continue;
      }

      for (std::size_t i = 0; i < n; i++)
        queue_[i].attempts++;
      // Only exhausted events drop; later ones keep their attempts.
      std::deque<Queued> kept;
      for (std::size_t i = 0; i < queue_.size(); i++) {
        if (i < n && queue_[i].attempts >= cfg_.max_send_attempts)
          dropped_++;
        else
          kept.push_back(std::move(queue_[i]));
      }
      queue_ = std::move(kept);
      consecutive_failures_++;
      std::int64_t delay = cfg_.retry_base_ms;
      for (int i = 1; i < consecutive_failures_ && delay < cfg_.retry_max_ms;
           i++)
        delay *= 2;
      retry_at_ = now() + std::min(delay, cfg_.retry_max_ms);
      return false;
    }
    return true;
  }

  void update(float dt) {
    if (!enabled() || queue_.empty())
      return;
    flush_timer_ += dt;
    if (queue_.size() < cfg_.max_batch &&
        flush_timer_ < cfg_.flush_interval_s)
      return;
    if (now() < retry_at_)
      return;
    flush();
  }

  void shutdown() {
    if (enabled())
      flush();
    cfg_.enabled = false;
    queue_.clear();
  }

private:
  struct Queued {
    Event event;
    int attempts = 0;
  };

  std::int64_t now() const {
    return cfg_.now_ms ? cfg_.now_ms() : detail::system_now_ms();
  }

  void mint_ids() {
    if (install_.empty())
      install_ = detail::load_or_create_install_id(cfg_, first_start_);
    if (session_.empty())
      session_ = cfg_.session_id_override.empty()
                     ? uuid::generate_v7().to_string()
                     : cfg_.session_id_override;
  }

  Config cfg_;
  std::unique_ptr<Provider> provider_;
  std::deque<Queued> queue_;
  std::function<Props()> quit_props_;
  std::string install_;
  std::string session_;
  bool first_start_ = false;
  bool quit_sent_ = false;
  std::int64_t started_ms_ = 0;
  std::int64_t retry_at_ = 0;
  int consecutive_failures_ = 0;
  float flush_timer_ = 0.f;
  std::uint64_t dropped_ = 0;
  std::uint64_t sent_batches_ = 0;
  std::uint64_t sent_events_ = 0;
};

}
