#pragma once

// The one seam between the telemetry client and a network. The client owns
// consent, batching, the spool and retry; a transport only POSTs the bytes
// it is handed and reports what came back. Keeping this header free of the
// ECS lets the macOS and Windows units compile on their own, and lets tests
// hand the client a fake instead of a socket.

#include <cctype>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace afterhours {

enum class TelemetryPostOutcome {
  Success,    // The server took the batch; the client may drop it.
  Retryable,  // Offline, timeout, 408, 429 or 5xx. Keep the spool.
  Permanent,  // The server refuses this batch as sent (other 4xx, a
              // redirect we won't follow). Retrying only wedges the queue
              // behind it, so the client drops that batch and counts it.
};

struct TelemetryPostResult {
  TelemetryPostOutcome outcome = TelemetryPostOutcome::Retryable;
  int status = 0;  // HTTP status, or 0 when no response arrived.
  // Server-asked delay from Retry-After, when it sent one we understand.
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

// Retry-After in its delay-seconds form. The HTTP-date form answers no
// value and the client's own backoff stands; guessing at a date the local
// clock may disagree with is worse than waiting the normal interval.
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

// A POST the client is willing to make: http or https, a host, and no
// whitespace or control bytes. A malformed endpoint keeps the queue intact
// instead of reaching a transport that would call it permanent and drop
// batches over a typo. There is deliberately no default endpoint anywhere
// in this plugin; a game supplies its own or nothing is sent.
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
  // Called on the client's worker thread when background flushing is on,
  // and never with the queue lock held. Implementations block until the
  // request finishes or times out, and shouldn't call back into the
  // client.
  virtual TelemetryPostResult post(const std::string &endpoint,
                                   const std::string &body,
                                   const std::string &content_type,
                                   int timeout_ms) = 0;
  virtual std::string_view name() const { return "custom"; }
};

// Defined by whichever opt-in native unit a game compiles:
// telemetry_native_macos.mm (NSURLSession, link Foundation),
// telemetry_native_windows.cpp (WinHTTP, link winhttp), or
// telemetry_native_unsupported.cpp where the answer is plainly none.
// Linking telemetry.h alone never pulls a network stack in.
std::unique_ptr<TelemetryTransport> make_native_telemetry_transport();

}  // namespace afterhours
