#pragma once

// The network seam, ECS-free so native units compile alone and tests
// hand the client a fake. A transport only POSTs bytes and reports back.

#include <cctype>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace afterhours {

enum class TelemetryPostOutcome {
  Success,
  Retryable,  // Offline, timeout, 408, 429, 5xx
  Permanent,  // Other 4xx, unfollowed redirect: drop, don't wedge the queue
};

struct TelemetryPostResult {
  TelemetryPostOutcome outcome = TelemetryPostOutcome::Retryable;
  int status = 0;  // HTTP status, or 0 when no response arrived.
  std::int64_t retry_after_ms = 0;

  static TelemetryPostResult success(int status = 200) {
    return {TelemetryPostOutcome::Success, status, 0};
  }
  static TelemetryPostResult retryable(int status = 0,
                                       std::int64_t retry_after_ms = 0) {
    return {TelemetryPostOutcome::Retryable, status, retry_after_ms};
  }
  static TelemetryPostResult permanent(int status = 0) {
    return {TelemetryPostOutcome::Permanent, status, 0};
  }
};

inline TelemetryPostResult
telemetry_result_for_status(int status, std::int64_t retry_after_ms = 0) {
  if (status >= 200 && status < 300)
    return TelemetryPostResult::success(status);
  if (status == 408 || status == 429 || status >= 500)
    return TelemetryPostResult::retryable(status, retry_after_ms);
  if (status <= 0) return TelemetryPostResult::retryable();
  return TelemetryPostResult::permanent(status);
}

// Delay-seconds only; an HTTP-date falls back to the client's backoff.
inline std::int64_t telemetry_retry_after_ms(std::string_view header) {
  while (!header.empty() &&
         std::isspace(static_cast<unsigned char>(header.front())))
    header.remove_prefix(1);
  while (!header.empty() &&
         std::isspace(static_cast<unsigned char>(header.back())))
    header.remove_suffix(1);
  if (header.empty()) return 0;
  std::int64_t seconds = 0;
  for (const char c : header) {
    if (c < '0' || c > '9') return 0;
    seconds = seconds * 10 + (c - '0');
    if (seconds > 86400) return 86400 * 1000;
  }
  return seconds * 1000;
}

// http(s), a host, no control bytes. Malformed keeps the queue intact
// rather than letting a transport drop batches over a typo.
inline bool telemetry_endpoint_usable(std::string_view endpoint) {
  std::string_view rest;
  if (endpoint.starts_with("https://"))
    rest = endpoint.substr(8);
  else if (endpoint.starts_with("http://"))
    rest = endpoint.substr(7);
  else
    return false;
  if (rest.empty() || rest.front() == '/' || rest.front() == '?' ||
      rest.front() == '#')
    return false;
  for (const unsigned char c : endpoint) {
    if (c <= 0x20 || c == 0x7f) return false;
  }
  return true;
}

struct TelemetryTransport {
  virtual ~TelemetryTransport() = default;
  // Worker thread, never under the queue lock. Block until done or
  // timeout; don't call back into the client.
  virtual TelemetryPostResult post(const std::string &endpoint,
                                   const std::string &body,
                                   const std::string &content_type,
                                   int timeout_ms) = 0;
  virtual std::string_view name() const { return "custom"; }
};

// From the opt-in native unit a game compiles (macOS/Windows/unsupported).
std::unique_ptr<TelemetryTransport> make_native_telemetry_transport();

}  // namespace afterhours
