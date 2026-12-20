#pragma once

// The HTTP transport for telemetry, and the only header that includes
// cpp-httplib. Include it in the one TU that constructs
// HttpGetTelemetryProvider; everything that only tracks events includes
// telemetry.h and parses none of this.

#include <cctype>
#include <string>
#include <string_view>

#if __has_include(<httplib.h>)
#include <httplib.h>
#else
#include "../../vendor/httplib.h"
#endif
#define AFTERHOURS_HAS_CPP_HTTPLIB 1

#include "telemetry.h"

namespace afterhours {

namespace telemetry_detail {

inline std::string url_encode(std::string_view input) {
  static constexpr char hex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(input.size() * 3);
  for (char ch : input) {
    const auto c = static_cast<unsigned char>(ch);
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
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
  std::string out;
  bool first = true;
  for (const auto &[k, v] : query) {
    if (!first) out += "&";
    first = false;
    out += url_encode(k);
    out += "=";
    out += url_encode(v);
  }
  return out;
}

struct EndpointParts {
  std::string host;
  std::string path;
  int port = 80;
};

inline bool parse_http_endpoint(const std::string &endpoint, EndpointParts &out) {
  static constexpr std::string_view kHttpPrefix = "http://";
  if (!endpoint.starts_with(kHttpPrefix)) return false;

  const std::string_view rest =
      std::string_view(endpoint).substr(kHttpPrefix.size());
  const size_t slash = rest.find('/');
  const std::string_view host_port =
      (slash == std::string_view::npos) ? rest : rest.substr(0, slash);
  if (host_port.empty()) return false;

  out.path =
      (slash == std::string_view::npos) ? "/" : std::string(rest.substr(slash));
  out.host.clear();
  out.port = 80;

  const size_t colon = host_port.find(':');
  if (colon == std::string_view::npos) {
    out.host = std::string(host_port);
    return true;
  }

  out.host = std::string(host_port.substr(0, colon));
  if (out.host.empty()) return false;
  const std::string port_text = std::string(host_port.substr(colon + 1));
  if (port_text.empty()) return false;

  try {
    out.port = std::stoi(port_text);
  } catch (...) {
    return false;
  }
  return out.port > 0;
}

}  // namespace telemetry_detail

struct HttpGetTelemetryProvider : TelemetryProvider {
  bool send_get(const std::string &endpoint,
                const TelemetryFields &query) override {
    telemetry_detail::EndpointParts parsed;
    if (!telemetry_detail::parse_http_endpoint(endpoint, parsed)) {
      log_warn("telemetry(HttpGet): unsupported endpoint {}", endpoint);
      return false;
    }

    const std::string request_path =
        parsed.path + "?" + telemetry_detail::build_query_string(query);

    httplib::Client client(parsed.host, parsed.port);
    client.set_connection_timeout(1, 0);
    client.set_read_timeout(1, 0);
    client.set_write_timeout(1, 0);
    auto res = client.Get(request_path);
    if (!res) {
      log_warn("telemetry(HttpGet): request failed host={} port={} path={}",
               parsed.host, parsed.port, parsed.path);
      return false;
    }
    if (res->status >= 200 && res->status < 300) {
      log_trace("telemetry(HttpGet): status={} path={}", res->status, parsed.path);
      return true;
    }
    log_warn("telemetry(HttpGet): response status={} endpoint={}", res->status,
             endpoint);
    return false;
  }
};

}  // namespace afterhours
