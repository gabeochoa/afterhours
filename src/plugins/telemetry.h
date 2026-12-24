#pragma once

// afterhours telemetry: consent, batching, an on-disk spool and retry, with
// the network itself behind TelemetryTransport (telemetry_transport.h).
//
// Nothing is sent unless a game configures its own endpoint AND consent is
// Allowed. There's no default endpoint, no account or application identity,
// and no event schema here: the library owns an envelope and the plumbing,
// the game owns what its events mean. Unset refuses events and mints no
// identifiers, so nothing collected before a consent prompt can go out after
// it. Denied refuses events too, and also erases whatever was queued or
// spooled under an earlier Allowed.
//
//   telemetry::Config config;
//   config.endpoint = my_endpoint;              // the game's, in game code
//   config.storage_dir = save_dir;              // install id + spool live here
//   config.consent = saved_choice;              // the game's settings own it
//   telemetry::init(config, make_native_telemetry_transport());
//   telemetry::register_update_systems(sm);
//   telemetry::set_consent(TelemetryConsent::Allowed);   // at the prompt
//   telemetry::track_event("level_finished", {{"seconds", 83}});
//
// make_native_telemetry_transport() comes from an opt-in compile unit, so
// including this header never pulls in a network stack. A game can equally
// pass its own transport, which is what the tests do.

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#if defined(__EMSCRIPTEN__) && __has_include(<emscripten.h>)
#include <emscripten.h>
#endif
#if defined(__EMSCRIPTEN__) && !defined(EMSCRIPTEN_KEEPALIVE)
#define EMSCRIPTEN_KEEPALIVE
#endif

#ifdef _WIN32
extern "C" __declspec(dllimport) int __stdcall MoveFileExW(const wchar_t *,
                                                           const wchar_t *,
                                                           unsigned long);
#endif

#if __has_include("httplib.h")
#include "httplib.h"
#define AFTERHOURS_HAS_CPP_HTTPLIB 1
#endif

#include "../core/base_component.h"
#include "../core/system.h"
#include "../developer.h"
#include "../ecs.h"
#include "../logging.h"
#include "telemetry_transport.h"
#include "telemetry_uuid.h"

namespace afterhours {

using TelemetryFields = std::unordered_map<std::string, std::string>;
// Typed properties, in sorted keys so a batch body is stable byte for byte.
// The game picks names and meaning; the client only refuses values it can't
// put in JSON honestly (nonfinite numbers, invalid UTF-8, empty keys).
using TelemetryValue = std::variant<std::string, std::int64_t, double, bool>;
using TelemetryProps = std::map<std::string, TelemetryValue>;
using TelemetryClock = std::function<std::int64_t()>;

enum class TelemetryConsent {
  Unset,    // Nobody has been asked, or the answer was forgotten.
  Allowed,  // The only state that collects or sends anything.
  Denied,   // Collects nothing, and erases what an earlier Allowed left.
};

inline std::string_view telemetry_consent_name(TelemetryConsent consent) {
  switch (consent) {
    case TelemetryConsent::Unset: return "unset";
    case TelemetryConsent::Allowed: return "allowed";
    case TelemetryConsent::Denied: return "denied";
  }
  return "unset";
}

inline std::optional<TelemetryConsent>
telemetry_consent_from_name(std::string_view name) {
  if (name == "unset") return TelemetryConsent::Unset;
  if (name == "allowed") return TelemetryConsent::Allowed;
  if (name == "denied") return TelemetryConsent::Denied;
  return std::nullopt;
}

template <typename T>
struct telemetry_traits;

// The old synchronous GET provider. It still works, one event per request,
// under the same consent gate and spool as batched POST; new games should
// prefer a TelemetryTransport.
struct TelemetryProvider {
  virtual ~TelemetryProvider() = default;
  virtual void init() {}
  virtual bool send_get(const std::string &endpoint,
                        const TelemetryFields &query) = 0;
  virtual void flush() {}
};

struct telemetry : developer::Plugin {
  struct Config {
    bool enabled = true;
    TelemetryConsent consent = TelemetryConsent::Unset;
    // No default, on purpose. Empty or malformed keeps events spooled.
    std::string endpoint;
    std::string game_version;
    std::string platform;  // empty means detect it
    std::string schema_version = "1";
    // Where the anonymous install id and the spool live, normally the
    // game's save directory. Empty keeps both in memory only, which suits
    // tests and builds that don't want to write anything.
    std::filesystem::path storage_dir;
    std::size_t max_queue = 256;          // events, oldest dropped first
    std::size_t max_batch = 50;           // events per POST
    std::size_t max_event_bytes = 8192;   // one serialized event
    std::size_t max_spool_bytes = 262144; // serialized events on disk
    // 0 keeps retrying a spooled batch across launches, which is what an
    // offline player needs. A positive value drops the head batch after
    // that many retries, as the GET provider always did.
    int max_retries = 0;
    std::int64_t flush_interval_ms = 30000;
    std::int64_t retry_base_ms = 1000;    // doubles per failure...
    std::int64_t retry_max_ms = 300000;   // ...up to here (Retry-After wins)
    int request_timeout_ms = 4000;
    // A worker thread owns the network so a slow endpoint can't stall a
    // frame. Tests turn it off and drive flush()/pump() with a fake clock;
    // the web has no thread here and flushes on the calling thread.
    bool background_flush = true;
    // Both run under the queue lock, so keep them cheap and don't call
    // back into the client from either.
    TelemetryClock clock;                  // empty means system time
    telemetry_uuid::EntropySource entropy; // empty means the OS source
  };

  struct Status {
    TelemetryConsent consent = TelemetryConsent::Unset;
    bool enabled = false;
    bool endpoint_configured = false;
    bool transport_ready = false;
    bool install_id_present = false;
    bool first_start = false;
    bool persistence_enabled = false;
    bool in_flight = false;
    std::size_t queued = 0;
    std::size_t spool_bytes = 0;
    std::uint64_t sent_batches = 0;
    std::uint64_t sent_events = 0;
    std::uint64_t dropped_events = 0;   // bounds, refusals by the server
    std::uint64_t refused_events = 0;   // consent, disabled, bad values
    std::uint64_t corrupt_spool_lines = 0;
    std::uint64_t storage_failures = 0;
    int consecutive_failures = 0;
    std::int64_t next_attempt_ms = 0;
  };

  struct ProvidesTelemetry : BaseComponent {
    Config config;
    std::string install_id;
    std::string session_id;
    bool first_start = false;
    std::uint64_t dropped_events = 0;
    std::uint64_t sent_batches = 0;
  };

  // Web lifecycle hooks. The library doesn't invent game events, so a game
  // that wants a quit event tracks it from on_exit; the flush after it is
  // the library's job. Callbacks run on the thread that delivered the hook.
  struct WebLifecycle {
    std::function<void()> on_exit;    // pagehide, before the flush
    std::function<void()> on_resume;  // pageshow, including bfcache returns
  };

  static void add_singleton_components(Entity &entity) {
    entity.addComponent<ProvidesTelemetry>();
    EntityHelper::registerSingleton<ProvidesTelemetry>(entity);
  }
  static void enforce_singletons(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<developer::EnforceSingleton<ProvidesTelemetry>>());
  }
  static void register_update_systems(SystemManager &sm);

  static void init(const Config &cfg,
                   std::unique_ptr<TelemetryTransport> transport);
  static void init(const Config &cfg,
                   std::unique_ptr<TelemetryProvider> injected_provider);
  static void shutdown();
  static bool initialized();

  static void set_consent(TelemetryConsent consent);
  static TelemetryConsent consent();
  static void set_enabled(bool enabled);
  static void set_transport(std::unique_ptr<TelemetryTransport> transport);
  static void set_background_flush(bool background);
  static void set_web_lifecycle(WebLifecycle lifecycle);

  static bool track_event(std::string_view event_name,
                          TelemetryProps props = {});
  // Escape hatch for non-typed experimentation, with string fields.
  static bool track_custom(std::string_view event_name,
                           const TelemetryFields &fields);

  template <typename T>
  static bool track(const T &event) {
    static_assert(
        requires {
          telemetry_traits<T>::name;
          telemetry_traits<T>::to_fields(event);
        },
        "Telemetry type must define telemetry_traits<T>::name and "
        "telemetry_traits<T>::to_fields(const T&)");
    return track_custom(telemetry_traits<T>::name,
                        telemetry_traits<T>::to_fields(event));
  }

  // Ask for an attempt now instead of at the interval. A retry deadline
  // still stands, because the server (or the backoff) already answered
  // when it wants to hear from us again. With a worker thread this returns
  // at once; without one it does the work here.
  static void flush();
  static void clear();
  static Status status();
  static std::string install_id();
  static std::string session_id();
  static std::vector<std::string> queued_event_names();

  // The three web hook bodies, callable anywhere so a game (or a test) can
  // drive them without a browser event.
  static void web_pagehide();
  static void web_visibility_hidden();
  static void web_pageshow();
};

struct NoopTelemetryProvider : TelemetryProvider {
  bool send_get(const std::string &, const TelemetryFields &) override {
    return true;
  }
};

static_assert(developer::PluginCore<telemetry>,
              "telemetry must implement the core plugin interface");

namespace telemetry_detail {

inline std::int64_t system_now_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(system_clock::now().time_since_epoch())
      .count();
}

inline std::string detect_platform() {
#if defined(__EMSCRIPTEN__)
  return "web";
#elif defined(__APPLE__)
  return "mac";
#elif defined(_WIN32)
  return "windows";
#elif defined(__linux__)
  return "linux";
#else
  return "unknown";
#endif
}

inline bool valid_utf8(std::string_view text) {
  std::size_t i = 0;
  while (i < text.size()) {
    const auto c = static_cast<unsigned char>(text[i]);
    if (c < 0x80) {
      ++i;
      continue;
    }
    std::size_t length = 0;
    std::uint32_t value = 0;
    if ((c & 0xe0) == 0xc0) {
      length = 2;
      value = c & 0x1f;
    } else if ((c & 0xf0) == 0xe0) {
      length = 3;
      value = c & 0x0f;
    } else if ((c & 0xf8) == 0xf0) {
      length = 4;
      value = c & 0x07;
    } else {
      return false;
    }
    if (i + length > text.size()) return false;
    for (std::size_t j = 1; j < length; ++j) {
      const auto next = static_cast<unsigned char>(text[i + j]);
      if ((next & 0xc0) != 0x80) return false;
      value = (value << 6) | (next & 0x3f);
    }
    const std::uint32_t floor =
        length == 2 ? 0x80u : (length == 3 ? 0x800u : 0x10000u);
    if (value < floor || value > 0x10ffff ||
        (value >= 0xd800 && value <= 0xdfff))
      return false;
    i += length;
  }
  return true;
}

inline std::string json_string(std::string_view text) {
  static constexpr char hex[] = "0123456789abcdef";
  std::string out = "\"";
  for (const unsigned char c : text) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          out += "\\u00";
          out.push_back(hex[c >> 4]);
          out.push_back(hex[c & 0x0f]);
        } else {
          out.push_back(static_cast<char>(c));
        }
    }
  }
  out.push_back('"');
  return out;
}

inline std::string number_text(double value) {
  char buffer[64];
  const auto result =
      std::to_chars(buffer, buffer + sizeof(buffer), value);
  return result.ec == std::errc() ? std::string(buffer, result.ptr) : "0";
}

inline std::string value_text(const TelemetryValue &value) {
  if (const auto *text = std::get_if<std::string>(&value)) return *text;
  if (const auto *number = std::get_if<std::int64_t>(&value))
    return std::to_string(*number);
  if (const auto *number = std::get_if<double>(&value))
    return number_text(*number);
  return std::get<bool>(value) ? "true" : "false";
}

inline bool valid_event(std::string_view name, const TelemetryProps &props) {
  if (name.empty() || !valid_utf8(name)) return false;
  for (const auto &[key, value] : props) {
    if (key.empty() || !valid_utf8(key)) return false;
    if (const auto *text = std::get_if<std::string>(&value);
        text && !valid_utf8(*text))
      return false;
    if (const auto *number = std::get_if<double>(&value);
        number && !std::isfinite(*number))
      return false;
  }
  return true;
}

// The spool is one event per line, tab separated, with percent escapes for
// the bytes that would break that shape. It isn't JSON because the client
// has to read it back after a crash, and pulling a JSON parser (and its
// compile unit) into every game that wants telemetry is a poor trade for a
// format nobody else ever sees.
inline std::string spool_escape(std::string_view text) {
  static constexpr char hex[] = "0123456789ABCDEF";
  std::string out;
  for (const unsigned char c : text) {
    if (c == '%' || c < 0x20 || c == 0x7f) {
      out.push_back('%');
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 0x0f]);
    } else {
      out.push_back(static_cast<char>(c));
    }
  }
  return out;
}

inline std::optional<std::string> spool_unescape(std::string_view text) {
  auto hex_value = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  std::string out;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '%') {
      out.push_back(text[i]);
      continue;
    }
    if (i + 2 >= text.size()) return std::nullopt;
    const int hi = hex_value(text[i + 1]);
    const int lo = hex_value(text[i + 2]);
    if (hi < 0 || lo < 0) return std::nullopt;
    out.push_back(static_cast<char>(hi * 16 + lo));
    i += 2;
  }
  return out;
}

struct QueuedEvent {
  std::string name;
  std::int64_t ts_ms = 0;
  // The context the event was tracked under. A spool that outlives a
  // launch (or an update) mustn't come back wearing the new session's
  // id or the new build's version.
  std::string session_id;
  std::string schema_version;
  std::string game_version;
  std::string platform;
  TelemetryProps props;
  std::string spool_line;  // exactly what the spool holds, newline aside
};

inline std::string spool_line_for(const QueuedEvent &event) {
  std::string line = "1\t" + std::to_string(event.ts_ms) + "\t" +
                     spool_escape(event.session_id) + "\t" +
                     spool_escape(event.schema_version) + "\t" +
                     spool_escape(event.game_version) + "\t" +
                     spool_escape(event.platform) + "\t" +
                     spool_escape(event.name);
  for (const auto &[key, value] : event.props) {
    line += "\t" + spool_escape(key) + "\t";
    if (std::holds_alternative<std::string>(value))
      line += "s";
    else if (std::holds_alternative<std::int64_t>(value))
      line += "i";
    else if (std::holds_alternative<double>(value))
      line += "d";
    else
      line += "b";
    line += "\t" + spool_escape(value_text(value));
  }
  return line;
}

template <typename Number>
inline std::optional<Number> parse_number(std::string_view text) {
  Number value{};
  const auto *first = text.data();
  const auto *last = text.data() + text.size();
  const auto result = std::from_chars(first, last, value);
  if (result.ec != std::errc() || result.ptr != last) return std::nullopt;
  return value;
}

inline std::optional<QueuedEvent> parse_spool_line(std::string_view line) {
  std::vector<std::string_view> parts;
  while (true) {
    const std::size_t tab = line.find('\t');
    parts.push_back(line.substr(0, tab));
    if (tab == std::string_view::npos) break;
    line.remove_prefix(tab + 1);
  }
  if (parts.size() < 7 || parts[0] != "1" || (parts.size() - 7) % 3 != 0)
    return std::nullopt;
  const auto ts = parse_number<std::int64_t>(parts[1]);
  if (!ts || *ts < 0 || *ts > 9000000000000000LL) return std::nullopt;
  QueuedEvent event;
  event.ts_ms = *ts;
  std::string *fields[] = {&event.session_id, &event.schema_version,
                           &event.game_version, &event.platform, &event.name};
  for (std::size_t i = 0; i < 5; ++i) {
    auto value = spool_unescape(parts[2 + i]);
    if (!value || !valid_utf8(*value)) return std::nullopt;
    *fields[i] = *value;
  }
  if (!telemetry_uuid::is_v4(event.session_id)) return std::nullopt;
  for (std::size_t i = 7; i < parts.size(); i += 3) {
    auto key = spool_unescape(parts[i]);
    auto text = spool_unescape(parts[i + 2]);
    if (!key || !text || event.props.contains(*key)) return std::nullopt;
    TelemetryValue value;
    if (parts[i + 1] == "s") {
      value = *text;
    } else if (parts[i + 1] == "i") {
      const auto number = parse_number<std::int64_t>(*text);
      if (!number) return std::nullopt;
      value = *number;
    } else if (parts[i + 1] == "d") {
      const auto number = parse_number<double>(*text);
      if (!number) return std::nullopt;
      value = *number;
    } else if (parts[i + 1] == "b") {
      if (*text != "true" && *text != "false") return std::nullopt;
      value = *text == "true";
    } else {
      return std::nullopt;
    }
    event.props.emplace(*key, std::move(value));
  }
  if (!valid_event(event.name, event.props)) return std::nullopt;
  event.spool_line = spool_line_for(event);
  return event;
}

inline bool replace_file(const std::filesystem::path &from,
                         const std::filesystem::path &to) {
#ifdef _WIN32
  constexpr unsigned long replace_existing = 0x1;
  constexpr unsigned long write_through = 0x8;
  return MoveFileExW(from.c_str(), to.c_str(),
                     replace_existing | write_through) != 0;
#else
  std::error_code error;
  std::filesystem::rename(from, to, error);
  return !error;
#endif
}

// Whole contents to a neighbour, then one rename, so a crash leaves the old
// spool or the new one and never half of either.
inline bool write_atomic(const std::filesystem::path &path,
                         const std::string &contents) {
  std::error_code error;
  if (path.has_parent_path())
    std::filesystem::create_directories(path.parent_path(), error);
  auto temporary = path;
  temporary += ".tmp";
  {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << contents;
    out.flush();
    if (!out) return false;
  }
  if (!replace_file(temporary, path)) {
    std::filesystem::remove(temporary, error);
    return false;
  }
  return true;
}

inline std::string url_encode(std::string_view input) {
  static constexpr char hex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(input.size() * 3);
  for (const unsigned char c : input) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
        c == '~') {
      out.push_back(static_cast<char>(c));
      continue;
    }
    out.push_back('%');
    out.push_back(hex[c >> 4]);
    out.push_back(hex[c & 0x0F]);
  }
  return out;
}

inline std::string build_query_string(const TelemetryFields &query) {
  // Sorted, unlike the map it came from, so a request is reproducible.
  std::vector<std::string> keys;
  keys.reserve(query.size());
  for (const auto &[key, _] : query) keys.push_back(key);
  std::sort(keys.begin(), keys.end());
  std::string out;
  for (const auto &key : keys) {
    if (!out.empty()) out += "&";
    out += url_encode(key) + "=" + url_encode(query.at(key));
  }
  return out;
}

struct EndpointParts {
  std::string host;
  std::string path;
  int port = 80;
};

inline bool parse_http_endpoint(const std::string &endpoint,
                                EndpointParts &out) {
  static constexpr std::string_view prefix = "http://";
  if (!endpoint.starts_with(prefix)) return false;
  const std::string_view rest =
      std::string_view(endpoint).substr(prefix.size());
  const std::size_t slash = rest.find('/');
  const std::string_view host_port =
      slash == std::string_view::npos ? rest : rest.substr(0, slash);
  if (host_port.empty()) return false;
  out.path =
      slash == std::string_view::npos ? "/" : std::string(rest.substr(slash));
  out.host.clear();
  out.port = 80;
  const std::size_t colon = host_port.find(':');
  if (colon == std::string_view::npos) {
    out.host = std::string(host_port);
    return true;
  }
  out.host = std::string(host_port.substr(0, colon));
  const auto port =
      parse_number<int>(host_port.substr(colon + 1));
  if (out.host.empty() || !port || *port <= 0) return false;
  out.port = *port;
  return true;
}

}  // namespace telemetry_detail

// The client itself, usable without the ECS. The plugin below is a singleton
// and a system around one of these, and the tests mostly drive it directly.
class TelemetryClient {
 public:
  TelemetryClient(telemetry::Config config,
                  std::unique_ptr<TelemetryTransport> transport)
      : config_(sanitize(std::move(config))),
        transport_(std::move(transport)) {
    start();
  }
  TelemetryClient(telemetry::Config config,
                  std::unique_ptr<TelemetryProvider> provider)
      : config_(sanitize(std::move(config))), provider_(std::move(provider)) {
    if (provider_) provider_->init();
    start();
  }
  ~TelemetryClient() { shutdown(); }
  TelemetryClient(const TelemetryClient &) = delete;
  TelemetryClient &operator=(const TelemetryClient &) = delete;

  bool track(std::string_view name, TelemetryProps props = {}) {
    {
      std::lock_guard lock(mutex_);
      if (closed_ || !config_.enabled ||
          config_.consent != TelemetryConsent::Allowed ||
          !telemetry_detail::valid_event(name, props)) {
        ++refused_events_;
        return false;
      }
      if (!ensure_ids_locked()) {
        ++refused_events_;
        return false;
      }
      telemetry_detail::QueuedEvent event;
      event.name = std::string(name);
      event.ts_ms = now_ms();
      event.props = std::move(props);
      event.session_id = session_id_;
      event.schema_version = config_.schema_version;
      event.game_version = config_.game_version;
      event.platform = config_.platform;
      event.spool_line = telemetry_detail::spool_line_for(event);
      const std::size_t bytes = event.spool_line.size() + 1;
      if (bytes > config_.max_event_bytes ||
          bytes > config_.max_spool_bytes) {
        ++refused_events_;
        return false;
      }
      const bool trimmed = make_room_locked(bytes);
      if (queue_.size() >= config_.max_queue ||
          spool_bytes_locked() + bytes > config_.max_spool_bytes) {
        // Everything still held is in flight, so the new event is the only
        // one that can give way.
        ++dropped_events_;
        return false;
      }
      queue_.push_back(std::move(event));
      if (trimmed || spool_dirty_)
        rewrite_spool_locked();
      else
        append_spool_locked(queue_.back().spool_line);
    }
    wake_.notify_all();
    return true;
  }

  void set_consent(TelemetryConsent consent) {
    {
      std::lock_guard lock(mutex_);
      if (config_.consent == consent && consent != TelemetryConsent::Denied)
        return;
      config_.consent = consent;
      if (consent == TelemetryConsent::Denied) {
        // A batch already on the wire can't be called back, but its result
        // mustn't resurrect anything: the generation moves and the worker
        // throws that answer away.
        ++generation_;
        queue_.clear();
        failures_ = 0;
        next_attempt_ms_ = 0;
        flush_requested_ = false;
        install_id_.clear();
        session_id_.clear();
        erase_spool_locked();
      } else if (consent == TelemetryConsent::Allowed && config_.enabled) {
        (void)ensure_ids_locked();
        if (spool_dirty_) rewrite_spool_locked();
      }
    }
    wake_.notify_all();
  }

  void set_enabled(bool enabled) {
    {
      std::lock_guard lock(mutex_);
      config_.enabled = enabled;
      if (enabled && config_.consent == TelemetryConsent::Allowed)
        (void)ensure_ids_locked();
    }
    wake_.notify_all();
  }

  void set_transport(std::unique_ptr<TelemetryTransport> transport) {
    {
      std::lock_guard lock(mutex_);
      transport_ = std::shared_ptr<TelemetryTransport>(std::move(transport));
      provider_.reset();
    }
    wake_.notify_all();
  }

  void set_background_flush(bool background) {
    if (background) {
      std::lock_guard lock(mutex_);
      config_.background_flush = true;
      start_worker_locked();
      wake_.notify_all();
      return;
    }
    {
      std::lock_guard lock(mutex_);
      config_.background_flush = false;
    }
    stop_worker();
  }

  void flush() {
    {
      std::lock_guard lock(mutex_);
      if (closed_ || queue_.empty()) return;
      flush_requested_ = true;
      if (worker_.joinable()) {
        wake_.notify_all();
        return;
      }
    }
    run_attempts();
  }

  // The per-frame nudge. With a worker it's nearly free; without one it
  // sends whatever the interval or a full batch has made due.
  void pump() {
    {
      std::lock_guard lock(mutex_);
      if (closed_ || worker_.joinable()) return;
    }
    run_attempts();
  }

  void clear() {
    std::lock_guard lock(mutex_);
    ++generation_;
    queue_.clear();
    failures_ = 0;
    next_attempt_ms_ = 0;
    flush_requested_ = false;
    erase_spool_locked();
  }

  // Stops the worker once any request in flight finishes (the request
  // timeout bounds that wait). The spool stays where it is: undelivered
  // events are the next launch's first batch, not this one's casualty.
  void shutdown() {
    {
      std::lock_guard lock(mutex_);
      if (closed_) return;
      closed_ = true;
    }
    stop_worker();
    if (provider_) provider_->flush();
  }

  telemetry::Status status() const {
    std::lock_guard lock(mutex_);
    telemetry::Status status;
    status.consent = config_.consent;
    status.enabled = config_.enabled;
    status.endpoint_configured =
        telemetry_endpoint_usable(config_.endpoint);
    status.transport_ready = transport_ != nullptr || provider_ != nullptr;
    status.install_id_present = !install_id_.empty();
    status.first_start = first_start_;
    status.persistence_enabled = !config_.storage_dir.empty();
    status.in_flight = in_flight_ > 0;
    status.queued = queue_.size();
    status.spool_bytes = spool_bytes_locked();
    status.sent_batches = sent_batches_;
    status.sent_events = sent_events_;
    status.dropped_events = dropped_events_;
    status.refused_events = refused_events_;
    status.corrupt_spool_lines = corrupt_spool_lines_;
    status.storage_failures = storage_failures_;
    status.consecutive_failures = failures_;
    status.next_attempt_ms = next_attempt_ms_;
    return status;
  }

  telemetry::Config config() const {
    std::lock_guard lock(mutex_);
    return config_;
  }
  std::string install_id() const {
    std::lock_guard lock(mutex_);
    return install_id_;
  }
  std::string session_id() const {
    std::lock_guard lock(mutex_);
    return session_id_;
  }
  // Names only, never properties: this exists for tests and E2E checks,
  // and a status dump shouldn't become a second copy of the data.
  std::vector<std::string> queued_event_names() const {
    std::lock_guard lock(mutex_);
    std::vector<std::string> names;
    names.reserve(queue_.size());
    for (const auto &event : queue_) names.push_back(event.name);
    return names;
  }

 private:
  static telemetry::Config sanitize(telemetry::Config config) {
    config.max_queue = std::max<std::size_t>(config.max_queue, 1);
    config.max_batch = std::clamp<std::size_t>(config.max_batch, 1,
                                               config.max_queue);
    config.max_event_bytes = std::max<std::size_t>(config.max_event_bytes, 64);
    config.max_spool_bytes = std::max<std::size_t>(config.max_spool_bytes, 64);
    config.flush_interval_ms =
        std::clamp<std::int64_t>(config.flush_interval_ms, 0, 86400000);
    config.retry_base_ms =
        std::clamp<std::int64_t>(config.retry_base_ms, 0, 86400000);
    config.retry_max_ms =
        std::clamp<std::int64_t>(config.retry_max_ms, 0, 86400000);
    config.retry_max_ms =
        std::max(config.retry_max_ms, config.retry_base_ms);
    if (config.request_timeout_ms <= 0) config.request_timeout_ms = 4000;
    if (!telemetry_detail::valid_utf8(config.game_version))
      config.game_version.clear();
    if (!telemetry_detail::valid_utf8(config.schema_version) ||
        config.schema_version.empty())
      config.schema_version = "1";
    if (config.platform.empty() ||
        !telemetry_detail::valid_utf8(config.platform))
      config.platform = telemetry_detail::detect_platform();
    return config;
  }

  void start() {
    std::lock_guard lock(mutex_);
    if (config_.consent == TelemetryConsent::Denied)
      erase_spool_locked();
    else
      load_spool_locked();
    if (config_.enabled && config_.consent == TelemetryConsent::Allowed) {
      (void)ensure_ids_locked();
      if (spool_dirty_) rewrite_spool_locked();
    }
    if (config_.background_flush) start_worker_locked();
  }

  std::int64_t now_ms() const {
    return config_.clock ? config_.clock()
                         : telemetry_detail::system_now_ms();
  }

  std::filesystem::path install_id_path() const {
    return config_.storage_dir / "telemetry_install_id.txt";
  }
  std::filesystem::path spool_path() const {
    return config_.storage_dir / "telemetry_spool.txt";
  }

  // Identifiers appear at the first Allowed and not a moment sooner. The
  // install id is random bytes and nothing else: no hostname, no account,
  // no hardware, so it says "same install" without saying whose.
  bool ensure_ids_locked() {
    if (install_id_.empty()) {
      if (!config_.storage_dir.empty()) {
        std::ifstream in(install_id_path(), std::ios::binary);
        std::string saved;
        if (in && std::getline(in, saved)) {
          while (!saved.empty() &&
                 (saved.back() == '\r' || saved.back() == ' ' ||
                  saved.back() == '\t'))
            saved.pop_back();
          if (telemetry_uuid::is_v4(saved)) install_id_ = saved;
        }
      }
      if (install_id_.empty()) {
        const auto minted = telemetry_uuid::generate_v4(config_.entropy);
        if (!minted) return false;
        install_id_ = *minted;
        first_start_ = true;
        if (!config_.storage_dir.empty() &&
            !telemetry_detail::write_atomic(install_id_path(),
                                            install_id_ + "\n"))
          ++storage_failures_;
      }
    }
    if (session_id_.empty()) {
      const auto minted = telemetry_uuid::generate_v4(config_.entropy);
      if (!minted) return false;
      session_id_ = *minted;
    }
    return true;
  }

  std::size_t spool_bytes_locked() const {
    std::size_t bytes = 0;
    for (const auto &event : queue_) bytes += event.spool_line.size() + 1;
    return bytes;
  }

  bool make_room_locked(std::size_t incoming) {
    bool trimmed = false;
    while (queue_.size() > in_flight_ &&
           (queue_.size() >= config_.max_queue ||
            spool_bytes_locked() + incoming > config_.max_spool_bytes)) {
      // Oldest first, past whatever is on the wire right now.
      queue_.erase(queue_.begin() + static_cast<long>(in_flight_));
      ++dropped_events_;
      trimmed = true;
    }
    return trimmed;
  }

  std::string spool_header_locked() const {
    return "afterhours-telemetry-spool\t1\t" + std::to_string(failures_) +
           "\t" + std::to_string(next_attempt_ms_) + "\n";
  }

  void load_spool_locked() {
    if (config_.storage_dir.empty()) return;
    std::ifstream in(spool_path(), std::ios::binary);
    if (!in) return;
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (first && line.starts_with("afterhours-telemetry-spool\t")) {
        first = false;
        std::stringstream parts(line);
        std::string magic, version, failures, next;
        if (std::getline(parts, magic, '\t') &&
            std::getline(parts, version, '\t') && version == "1" &&
            std::getline(parts, failures, '\t') &&
            std::getline(parts, next, '\t')) {
          if (const auto value =
                  telemetry_detail::parse_number<int>(failures))
            failures_ = std::max(*value, 0);
          if (const auto value =
                  telemetry_detail::parse_number<std::int64_t>(next))
            next_attempt_ms_ = *value;
        } else {
          ++corrupt_spool_lines_;
          spool_dirty_ = true;
        }
        continue;
      }
      first = false;
      if (line.empty()) continue;
      auto event = telemetry_detail::parse_spool_line(line);
      if (!event) {
        ++corrupt_spool_lines_;
        spool_dirty_ = true;
        continue;
      }
      if (event->spool_line.size() + 1 > config_.max_event_bytes) {
        ++dropped_events_;
        spool_dirty_ = true;
        continue;
      }
      queue_.push_back(std::move(*event));
      while (queue_.size() > config_.max_queue) {
        queue_.pop_front();
        ++dropped_events_;
        spool_dirty_ = true;
      }
    }
    while (!queue_.empty() && (queue_.size() > config_.max_queue ||
                               spool_bytes_locked() >
                                   config_.max_spool_bytes)) {
      queue_.pop_front();
      ++dropped_events_;
      spool_dirty_ = true;
    }
  }

  void append_spool_locked(const std::string &line) {
    if (config_.storage_dir.empty()) return;
    std::error_code error;
    std::filesystem::create_directories(config_.storage_dir, error);
    const bool exists = std::filesystem::exists(spool_path(), error);
    std::ofstream out(spool_path(), std::ios::binary | std::ios::app);
    if (!out) {
      ++storage_failures_;
      spool_dirty_ = true;
      return;
    }
    if (!exists) out << spool_header_locked();
    out << line << '\n';
    out.flush();
    if (!out) {
      ++storage_failures_;
      spool_dirty_ = true;
    }
  }

  void rewrite_spool_locked() {
    spool_dirty_ = false;
    if (config_.storage_dir.empty()) return;
    if (queue_.empty()) {
      erase_spool_locked();
      return;
    }
    std::string contents = spool_header_locked();
    for (const auto &event : queue_) contents += event.spool_line + "\n";
    if (!telemetry_detail::write_atomic(spool_path(), contents)) {
      ++storage_failures_;
      spool_dirty_ = true;
    }
  }

  void erase_spool_locked() {
    spool_dirty_ = false;
    if (config_.storage_dir.empty()) return;
    std::error_code error;
    std::filesystem::remove(spool_path(), error);
    auto temporary = spool_path();
    temporary += ".tmp";
    std::filesystem::remove(temporary, error);
  }

  bool due_locked(std::int64_t now) const {
    if (closed_ || !config_.enabled ||
        config_.consent != TelemetryConsent::Allowed || queue_.empty() ||
        in_flight_ > 0 || install_id_.empty() ||
        !telemetry_endpoint_usable(config_.endpoint) ||
        (!transport_ && !provider_))
      return false;
    if (now < next_attempt_ms_) return false;
    // A scheduled retry is due on its own deadline; making it also wait
    // out a fresh flush interval would stretch every backoff.
    return failures_ > 0 || flush_requested_ ||
           queue_.size() >= config_.max_batch ||
           now - queue_.front().ts_ms >= config_.flush_interval_ms;
  }

  std::string batch_body_locked(
      const std::vector<telemetry_detail::QueuedEvent> &batch) const {
    using telemetry_detail::json_string;
    const auto &head = batch.front();  // batches never mix contexts
    std::string body =
        "{\"schema_version\":" + json_string(head.schema_version);
    if (!head.game_version.empty())
      body += ",\"game_version\":" + json_string(head.game_version);
    body += ",\"platform\":" + json_string(head.platform);
    body += ",\"install_id\":" + json_string(install_id_);
    body += ",\"session_id\":" + json_string(head.session_id);
    body += ",\"events\":[";
    bool first_event = true;
    for (const auto &event : batch) {
      if (!first_event) body += ",";
      first_event = false;
      body += "{\"event\":" + json_string(event.name);
      body += ",\"ts_ms\":" + std::to_string(event.ts_ms);
      body += ",\"props\":{";
      bool first_prop = true;
      for (const auto &[key, value] : event.props) {
        if (!first_prop) body += ",";
        first_prop = false;
        body += json_string(key) + ":";
        if (const auto *text = std::get_if<std::string>(&value))
          body += json_string(*text);
        else
          body += telemetry_detail::value_text(value);
      }
      body += "}}";
    }
    body += "]}";
    return body;
  }

  TelemetryFields query_locked(
      const telemetry_detail::QueuedEvent &event) const {
    TelemetryFields query;
    for (const auto &[key, value] : event.props)
      query[key] = telemetry_detail::value_text(value);
    query["event"] = event.name;
    query["ts"] = std::to_string(event.ts_ms);
    query["install_id"] = install_id_;
    query["session"] = event.session_id;
    query["ver"] = event.game_version;
    query["platform"] = event.platform;
    query["schema_version"] = event.schema_version;
    return query;
  }

  std::int64_t retry_delay_locked(std::int64_t retry_after_ms) const {
    std::int64_t delay = config_.retry_base_ms;
    for (int i = 1; i < failures_ && delay < config_.retry_max_ms; ++i)
      delay = std::min(config_.retry_max_ms, delay * 2);
    return std::max(delay, retry_after_ms);
  }

  void run_attempts() {
    while (true) {
      std::vector<telemetry_detail::QueuedEvent> batch;
      std::shared_ptr<TelemetryTransport> transport;
      std::shared_ptr<TelemetryProvider> provider;
      std::string endpoint;
      std::string body;
      TelemetryFields query;
      int timeout_ms = 0;
      std::uint64_t generation = 0;
      {
        std::lock_guard lock(mutex_);
        if (!due_locked(now_ms())) return;
        std::size_t count = 1;
        if (transport_) {
          const auto &head = queue_.front();
          while (count < std::min(config_.max_batch, queue_.size()) &&
                 queue_[count].session_id == head.session_id &&
                 queue_[count].schema_version == head.schema_version &&
                 queue_[count].game_version == head.game_version &&
                 queue_[count].platform == head.platform)
            ++count;
        }
        batch.assign(queue_.begin(),
                     queue_.begin() + static_cast<long>(count));
        transport = transport_;
        provider = provider_;
        endpoint = config_.endpoint;
        timeout_ms = config_.request_timeout_ms;
        generation = generation_;
        body = transport ? batch_body_locked(batch) : std::string{};
        if (!transport) query = query_locked(batch.front());
        in_flight_ = count;
      }

      // The queue lock isn't held here, which is the whole point: tracking
      // an event can't wait on a socket.
      TelemetryPostResult result;
      if (transport) {
        result = transport->post(endpoint, body, "application/json",
                                 timeout_ms);
      } else {
        result = provider->send_get(endpoint, query)
                     ? TelemetryPostResult::success()
                     : TelemetryPostResult::retryable();
      }

      std::lock_guard lock(mutex_);
      in_flight_ = 0;
      if (generation != generation_) continue;  // denied or cleared midway
      const auto drop_head = [&] {
        const std::size_t count = std::min(batch.size(), queue_.size());
        queue_.erase(queue_.begin(),
                     queue_.begin() + static_cast<long>(count));
        return count;
      };
      if (result.outcome == TelemetryPostOutcome::Success) {
        sent_events_ += drop_head();
        ++sent_batches_;
        failures_ = 0;
        next_attempt_ms_ = 0;
        if (queue_.empty()) flush_requested_ = false;
        rewrite_spool_locked();
        continue;
      }
      if (result.outcome == TelemetryPostOutcome::Permanent) {
        dropped_events_ += drop_head();
        failures_ = 0;
        next_attempt_ms_ = 0;
        if (queue_.empty()) flush_requested_ = false;
        rewrite_spool_locked();
        log_warn("telemetry: endpoint refused a batch for good (status {})",
                 result.status);
        continue;
      }
      ++failures_;
      flush_requested_ = false;
      if (config_.max_retries > 0 && failures_ > config_.max_retries) {
        dropped_events_ += drop_head();
        failures_ = 0;
        next_attempt_ms_ = 0;
        rewrite_spool_locked();
        continue;
      }
      next_attempt_ms_ = now_ms() + retry_delay_locked(result.retry_after_ms);
      rewrite_spool_locked();
      return;
    }
  }

  void start_worker_locked() {
#if defined(__EMSCRIPTEN__)
    // No thread to own here, and pretending otherwise would just move the
    // hang. update systems and the web hooks flush on the calling thread.
    return;
#else
    if (closed_ || worker_.joinable()) return;
    worker_stop_ = false;
    worker_ = std::thread([this] { worker_loop(); });
#endif
  }

  void stop_worker() {
    {
      std::lock_guard lock(mutex_);
      worker_stop_ = true;
    }
    wake_.notify_all();
    if (worker_.joinable() &&
        worker_.get_id() != std::this_thread::get_id())
      worker_.join();
  }

  void worker_loop() {
    while (true) {
      run_attempts();
      std::unique_lock lock(mutex_);
      if (worker_stop_) return;
      // Sleep until something is due, but wake to re-read the clock at
      // least once a second: a laptop that slept shouldn't overshoot its
      // retry by the length of the nap.
      std::optional<std::int64_t> wait_ms;
      if (!queue_.empty() && config_.enabled &&
          config_.consent == TelemetryConsent::Allowed &&
          !install_id_.empty() &&
          telemetry_endpoint_usable(config_.endpoint) &&
          (transport_ || provider_)) {
        const std::int64_t now = now_ms();
        std::int64_t due = queue_.front().ts_ms + config_.flush_interval_ms;
        if (failures_ > 0 || flush_requested_ ||
            queue_.size() >= config_.max_batch)
          due = now;
        due = std::max(due, next_attempt_ms_);
        wait_ms = std::clamp<std::int64_t>(due - now, 1, 1000);
      }
      if (wait_ms)
        wake_.wait_for(lock, std::chrono::milliseconds(*wait_ms));
      else
        wake_.wait(lock);
      if (worker_stop_) return;
    }
  }

  telemetry::Config config_;
  std::shared_ptr<TelemetryTransport> transport_;
  std::shared_ptr<TelemetryProvider> provider_;
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<telemetry_detail::QueuedEvent> queue_;
  std::string install_id_;
  std::string session_id_;
  bool first_start_ = false;
  bool flush_requested_ = false;
  bool spool_dirty_ = false;
  bool closed_ = false;
  bool worker_stop_ = false;
  std::size_t in_flight_ = 0;
  std::uint64_t generation_ = 0;
  int failures_ = 0;
  std::int64_t next_attempt_ms_ = 0;
  std::uint64_t sent_batches_ = 0;
  std::uint64_t sent_events_ = 0;
  std::uint64_t dropped_events_ = 0;
  std::uint64_t refused_events_ = 0;
  std::uint64_t corrupt_spool_lines_ = 0;
  std::uint64_t storage_failures_ = 0;
  std::thread worker_;
};

struct HttpGetTelemetryProvider : TelemetryProvider {
  bool send_get(const std::string &endpoint,
                const TelemetryFields &query) override {
    telemetry_detail::EndpointParts parsed;
    if (!telemetry_detail::parse_http_endpoint(endpoint, parsed)) {
      // The endpoint itself stays out of the log; a game may have put a
      // token in its query string.
      log_warn("telemetry(HttpGet): endpoint isn't plain http");
      return false;
    }
    const std::string request_path =
        parsed.path + "?" + telemetry_detail::build_query_string(query);
#if defined(AFTERHOURS_HAS_CPP_HTTPLIB)
    httplib::Client client(parsed.host, parsed.port);
    client.set_connection_timeout(1, 0);
    client.set_read_timeout(1, 0);
    client.set_write_timeout(1, 0);
    auto res = client.Get(request_path);
    if (!res) {
      log_warn("telemetry(HttpGet): request failed");
      return false;
    }
    if (res->status >= 200 && res->status < 300) return true;
    log_warn("telemetry(HttpGet): response status={}", res->status);
    return false;
#else
    log_warn("telemetry(HttpGet): cpp-httplib unavailable; add httplib.h to "
             "the include path, or compile a native transport unit");
    (void)request_path;
    return false;
#endif
  }
};

namespace telemetry_detail {

inline std::unique_ptr<TelemetryClient> &client() {
  static std::unique_ptr<TelemetryClient> value;
  return value;
}

inline telemetry::WebLifecycle &web_lifecycle() {
  static telemetry::WebLifecycle value;
  return value;
}

inline void sync_state(telemetry::ProvidesTelemetry &state,
                       bool full_config = false) {
  if (!client()) return;
  const auto status = client()->status();
  if (full_config) state.config = client()->config();
  state.config.consent = status.consent;
  state.config.enabled = status.enabled;
  state.install_id = client()->install_id();
  state.session_id = client()->session_id();
  state.first_start = status.first_start;
  state.dropped_events = status.dropped_events;
  state.sent_batches = status.sent_batches;
}

inline void sync_singleton(bool full_config = false) {
  if (auto *state =
          EntityHelper::get_singleton_cmp<telemetry::ProvidesTelemetry>())
    sync_state(*state, full_config);
}

inline void install_web_hooks() {
#if defined(__EMSCRIPTEN__)
  static bool registered = false;
  if (registered) return;
  registered = true;
  EM_ASM({
    try {
      window.addEventListener('pagehide', function() {
        try { Module._afterhours_telemetry_pagehide_hook(); } catch (e) {}
      });
      document.addEventListener('visibilitychange', function() {
        try {
          if (document.hidden)
            Module._afterhours_telemetry_visibility_hook();
        } catch (e) {}
      });
      window.addEventListener('pageshow', function() {
        try { Module._afterhours_telemetry_pageshow_hook(); } catch (e) {}
      });
    } catch (e) {}
  });
#endif
}

struct TelemetryFlushSystem : System<telemetry::ProvidesTelemetry> {
  void for_each_with(Entity &, telemetry::ProvidesTelemetry &state,
                     const float) override {
    if (client()) client()->pump();
    sync_state(state);
  }
};

}  // namespace telemetry_detail

inline void telemetry::register_update_systems(SystemManager &sm) {
  sm.register_update_system(
      std::make_unique<telemetry_detail::TelemetryFlushSystem>());
}

namespace telemetry_detail {
inline bool ensure_singleton_entity() {
  if (EntityHelper::get_default_collection()
          .has_singleton<telemetry::ProvidesTelemetry>())
    return false;
  Entity &entity = EntityHelper::createPermanentEntity();
  telemetry::add_singleton_components(entity);
  EntityHelper::merge_entity_arrays();
  return EntityHelper::get_singleton_cmp<telemetry::ProvidesTelemetry>() !=
         nullptr;
}
}  // namespace telemetry_detail

inline void telemetry::init(const Config &cfg,
                            std::unique_ptr<TelemetryTransport> transport) {
  if (!telemetry_detail::ensure_singleton_entity()) return;
  telemetry_detail::client() =
      std::make_unique<TelemetryClient>(cfg, std::move(transport));
  telemetry_detail::install_web_hooks();
  telemetry_detail::sync_singleton(true);
}

inline void telemetry::init(
    const Config &cfg, std::unique_ptr<TelemetryProvider> injected_provider) {
  if (!telemetry_detail::ensure_singleton_entity()) return;
  telemetry_detail::client() =
      std::make_unique<TelemetryClient>(cfg, std::move(injected_provider));
  telemetry_detail::install_web_hooks();
  telemetry_detail::sync_singleton(true);
}

inline void telemetry::shutdown() {
  telemetry_detail::sync_singleton();
  if (telemetry_detail::client()) telemetry_detail::client()->shutdown();
  telemetry_detail::client().reset();
  telemetry_detail::web_lifecycle() = {};
}

inline bool telemetry::initialized() {
  return telemetry_detail::client() != nullptr;
}

inline void telemetry::set_consent(TelemetryConsent consent) {
  if (telemetry_detail::client())
    telemetry_detail::client()->set_consent(consent);
  telemetry_detail::sync_singleton();
}

inline TelemetryConsent telemetry::consent() {
  return status().consent;
}

inline void telemetry::set_enabled(bool enabled) {
  if (telemetry_detail::client())
    telemetry_detail::client()->set_enabled(enabled);
  telemetry_detail::sync_singleton();
}

inline void telemetry::set_transport(
    std::unique_ptr<TelemetryTransport> transport) {
  if (telemetry_detail::client())
    telemetry_detail::client()->set_transport(std::move(transport));
}

inline void telemetry::set_background_flush(bool background) {
  if (telemetry_detail::client())
    telemetry_detail::client()->set_background_flush(background);
}

inline void telemetry::set_web_lifecycle(WebLifecycle lifecycle) {
  telemetry_detail::web_lifecycle() = std::move(lifecycle);
}

inline bool telemetry::track_event(std::string_view event_name,
                                   TelemetryProps props) {
  return telemetry_detail::client() &&
         telemetry_detail::client()->track(event_name, std::move(props));
}

inline bool telemetry::track_custom(std::string_view event_name,
                                    const TelemetryFields &fields) {
  TelemetryProps props;
  for (const auto &[key, value] : fields) props.emplace(key, value);
  return track_event(event_name, std::move(props));
}

inline void telemetry::flush() {
  if (telemetry_detail::client()) telemetry_detail::client()->flush();
  telemetry_detail::sync_singleton();
}

inline void telemetry::clear() {
  if (telemetry_detail::client()) telemetry_detail::client()->clear();
  telemetry_detail::sync_singleton();
}

inline telemetry::Status telemetry::status() {
  return telemetry_detail::client() ? telemetry_detail::client()->status()
                                    : telemetry::Status{};
}

inline std::string telemetry::install_id() {
  return telemetry_detail::client() ? telemetry_detail::client()->install_id()
                                    : std::string{};
}

inline std::string telemetry::session_id() {
  return telemetry_detail::client() ? telemetry_detail::client()->session_id()
                                    : std::string{};
}

inline std::vector<std::string> telemetry::queued_event_names() {
  return telemetry_detail::client()
             ? telemetry_detail::client()->queued_event_names()
             : std::vector<std::string>{};
}

inline void telemetry::web_pagehide() {
  if (telemetry_detail::web_lifecycle().on_exit)
    telemetry_detail::web_lifecycle().on_exit();
  flush();
}

inline void telemetry::web_visibility_hidden() { flush(); }

inline void telemetry::web_pageshow() {
  if (telemetry_detail::web_lifecycle().on_resume)
    telemetry_detail::web_lifecycle().on_resume();
}

struct TelemetryPlugin {
  telemetry::Config config{};
  std::function<std::unique_ptr<TelemetryTransport>()> transport_factory{};
  // The older GET provider, used only when no transport factory is set.
  std::function<std::unique_ptr<TelemetryProvider>()> provider_factory{};

  void install(PluginContext &ctx) const {
    const bool existed =
        ctx.collection.has_singleton<telemetry::ProvidesTelemetry>();
    auto &state = ctx.ensure_singleton<telemetry::ProvidesTelemetry>();
    if (!existed) {
      if (transport_factory)
        telemetry_detail::client() =
            std::make_unique<TelemetryClient>(config, transport_factory());
      else
        telemetry_detail::client() = std::make_unique<TelemetryClient>(
            config, provider_factory ? provider_factory()
                                     : std::unique_ptr<TelemetryProvider>{});
      telemetry_detail::install_web_hooks();
      telemetry_detail::sync_state(state, true);
    }
    ctx.add_system(
        Stage::Update,
        std::make_unique<telemetry_detail::TelemetryFlushSystem>());
  }
};
static_assert(InstallablePlugin<TelemetryPlugin>);

}  // namespace afterhours

#if defined(__EMSCRIPTEN__)
// C-213: these live in a header, so every translation unit that includes it
// would otherwise offer wasm-ld the same three symbols. inline plus weak
// linkage lets the linker keep one copy, and KEEPALIVE stops it dropping
// that copy as unreferenced.
extern "C" {
inline __attribute__((weak)) EMSCRIPTEN_KEEPALIVE void
afterhours_telemetry_pagehide_hook() {
  afterhours::telemetry::web_pagehide();
}
inline __attribute__((weak)) EMSCRIPTEN_KEEPALIVE void
afterhours_telemetry_visibility_hook() {
  afterhours::telemetry::web_visibility_hidden();
}
inline __attribute__((weak)) EMSCRIPTEN_KEEPALIVE void
afterhours_telemetry_pageshow_hook() {
  afterhours::telemetry::web_pageshow();
}
}  // extern "C"
#endif
