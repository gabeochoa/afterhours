// Opt-in Windows telemetry transport: compile this unit and link winhttp
// (MSVC gets that from the pragma below; MinGW wants -lwinhttp). WinHTTP
// brings the system trust store and proxy configuration with it, so a
// desktop build doesn't carry OpenSSL for a few JSON posts.

#include "telemetry_transport.h"

#ifndef _WIN32
#error "telemetry_native_windows.cpp is the Windows unit; compile the macOS or unsupported unit instead"
#endif

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>

#if defined(_MSC_VER)
#pragma comment(lib, "winhttp.lib")
#endif

namespace afterhours {
namespace {

struct WinHttpHandle {
  HINTERNET value = nullptr;
  explicit WinHttpHandle(HINTERNET handle = nullptr) : value(handle) {}
  ~WinHttpHandle() {
    if (value) WinHttpCloseHandle(value);
  }
  WinHttpHandle(const WinHttpHandle &) = delete;
  WinHttpHandle &operator=(const WinHttpHandle &) = delete;
  explicit operator bool() const { return value != nullptr; }
};

std::wstring widen(const std::string &text) {
  if (text.empty()) return {};
  const int length = MultiByteToWideChar(
      CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
      static_cast<int>(text.size()), nullptr, 0);
  if (length <= 0) return {};
  std::wstring out(static_cast<std::size_t>(length), L'\0');
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                          static_cast<int>(text.size()), out.data(),
                          length) != length)
    return {};
  return out;
}

std::string narrow(const std::wstring &text) {
  if (text.empty()) return {};
  const int length = WideCharToMultiByte(
      CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
      nullptr, nullptr);
  if (length <= 0) return {};
  std::string out(static_cast<std::size_t>(length), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(),
                      static_cast<int>(text.size()), out.data(), length,
                      nullptr, nullptr);
  return out;
}

struct WinHttpTelemetryTransport : TelemetryTransport {
  TelemetryPostResult post(const std::string &endpoint,
                           const std::string &body,
                           const std::string &content_type,
                           int timeout_ms) override {
    if (!telemetry_endpoint_usable(endpoint) ||
        body.size() > 16u * 1024u * 1024u)
      return TelemetryPostResult::permanent();
    const std::wstring url = widen(endpoint);
    if (url.empty()) return TelemetryPostResult::permanent();

    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    wchar_t host[256] = {};
    wchar_t path[2048] = {};
    wchar_t extra[2048] = {};
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = 2048;
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0,
                         &parts) ||
        parts.dwHostNameLength == 0 ||
        (parts.nScheme != INTERNET_SCHEME_HTTP &&
         parts.nScheme != INTERNET_SCHEME_HTTPS))
      return TelemetryPostResult::permanent();
    std::wstring target(path, parts.dwUrlPathLength);
    if (target.empty()) target = L"/";
    target.append(extra, parts.dwExtraInfoLength);

    WinHttpHandle session(WinHttpOpen(
        L"afterhours-telemetry/1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) return TelemetryPostResult::retryable();
    const int timeout = timeout_ms > 0 ? timeout_ms : 4000;
    WinHttpSetTimeouts(session.value, timeout, timeout, timeout, timeout);

    WinHttpHandle connection(WinHttpConnect(
        session.value, std::wstring(host, parts.dwHostNameLength).c_str(),
        parts.nPort, 0));
    if (!connection) return TelemetryPostResult::retryable();
    WinHttpHandle request(WinHttpOpenRequest(
        connection.value, L"POST", target.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
        parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
    if (!request) return TelemetryPostResult::retryable();

    // A redirect could walk an https endpoint down to http, or off to a
    // host the game never named. Refuse it and let the client see the 3xx.
    DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(request.value, WINHTTP_OPTION_REDIRECT_POLICY,
                     &redirects, sizeof(redirects));

    std::wstring headers;
    if (!content_type.empty())
      headers = L"Content-Type: " + widen(content_type) + L"\r\n";
    if (!WinHttpSendRequest(
            request.value,
            headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
            static_cast<DWORD>(headers.size()),
            const_cast<char *>(body.data()),
            static_cast<DWORD>(body.size()),
            static_cast<DWORD>(body.size()), 0) ||
        !WinHttpReceiveResponse(request.value, nullptr))
      return TelemetryPostResult::retryable();

    DWORD status = 0;
    DWORD status_size = sizeof(status);
    if (!WinHttpQueryHeaders(
            request.value,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
            WINHTTP_NO_HEADER_INDEX))
      return TelemetryPostResult::retryable();

    std::int64_t retry_after_ms = 0;
    wchar_t retry[128] = {};
    DWORD retry_size = sizeof(retry);
    if (WinHttpQueryHeaders(request.value, WINHTTP_QUERY_RETRY_AFTER,
                            WINHTTP_HEADER_NAME_BY_INDEX, retry, &retry_size,
                            WINHTTP_NO_HEADER_INDEX))
      retry_after_ms = telemetry_retry_after_ms(narrow(retry));
    return telemetry_result_for_status(static_cast<int>(status),
                                       retry_after_ms);
  }

  std::string_view name() const override { return "winhttp"; }
};

}  // namespace

std::unique_ptr<TelemetryTransport> make_native_telemetry_transport() {
  return std::make_unique<WinHttpTelemetryTransport>();
}

}  // namespace afterhours
