#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace afterhours {
namespace stream {

// Decoders for byte streams that arrive in whatever chunks a pipe or a
// socket delivers. Each one yields whole messages, holds a trailing
// partial, and treats a malformed or oversized message as a sticky error
// rather than a hang. There's no transport here: who opens the connection,
// and what the messages mean, stays with the app.

struct SSEEvent {
  std::string type = "message";
  std::string data;
  std::string id;
  std::optional<std::int64_t> retry_ms;
  bool operator==(const SSEEvent &) const = default;
};

// Server-sent events. Comments and unknown fields are ignored, data lines
// join with a newline, the id carries forward, and a retry field updates
// retry_ms() for the connection policy. A block with no data dispatches
// nothing, which is what makes comment heartbeats free.
class SSEDecoder {
public:
  static constexpr std::size_t DEFAULT_MAX_EVENT = 1024 * 1024;
  explicit SSEDecoder(std::size_t max_event = DEFAULT_MAX_EVENT)
      : max_event_bytes(max_event) {}

  void feed(std::string_view bytes) {
    if (error_text.empty())
      buffer.append(bytes);
  }
  // Ends the stream: a final CR is a line ending, not half of a CRLF.
  void finish() { finished = true; }

  std::optional<SSEEvent> next() {
    while (error_text.empty()) {
      const auto line = take_line();
      if (!line) {
        if (buffer.size() > max_event_bytes)
          error_text = "event too large";
        return std::nullopt;
      }
      if (line->empty()) {
        if (auto event = dispatch())
          return event;
        continue;
      }
      if (line->starts_with(':'))
        continue;
      const std::size_t colon = line->find(':');
      const std::string_view field = std::string_view(*line).substr(0, colon);
      std::string_view value;
      if (colon != std::string::npos) {
        value = std::string_view(*line).substr(colon + 1);
        if (value.starts_with(' '))
          value.remove_prefix(1);
      }
      if (field == "data") {
        if (has_data)
          data += '\n';
        data += value;
        has_data = true;
        if (data.size() > max_event_bytes)
          error_text = "event too large";
      } else if (field == "event") {
        type = std::string(value);
      } else if (field == "id") {
        if (value.find('\0') == std::string_view::npos)
          id = std::string(value);
      } else if (field == "retry") {
        if (auto ms = digits(value)) {
          retry = ms;
          block_retry = ms;
        }
      }
    }
    return std::nullopt;
  }

  [[nodiscard]] const std::string &error() const { return error_text; }
  [[nodiscard]] std::optional<std::int64_t> retry_ms() const { return retry; }
  [[nodiscard]] const std::string &last_id() const { return id; }
  [[nodiscard]] std::size_t buffered() const { return buffer.size(); }

private:
  static std::optional<std::int64_t> digits(std::string_view value) {
    if (value.empty())
      return std::nullopt;
    std::int64_t out = 0;
    for (char c : value) {
      if (c < '0' || c > '9')
        return std::nullopt;
      out = out * 10 + (c - '0');
      if (out > 24 * 60 * 60 * 1000)
        return std::nullopt;
    }
    return out;
  }

  std::optional<std::string> take_line() {
    for (std::size_t i = 0; i < buffer.size(); ++i) {
      if (buffer[i] == '\n') {
        std::string line = buffer.substr(0, i);
        buffer.erase(0, i + 1);
        return line;
      }
      if (buffer[i] == '\r') {
        if (i + 1 == buffer.size() && !finished)
          return std::nullopt;
        std::string line = buffer.substr(0, i);
        buffer.erase(0, i + (i + 1 < buffer.size() && buffer[i + 1] == '\n'
                                 ? 2
                                 : 1));
        return line;
      }
    }
    return std::nullopt;
  }

  std::optional<SSEEvent> dispatch() {
    SSEEvent event{type.empty() ? "message" : type, data, id, block_retry};
    const bool any = has_data && !data.empty();
    type.clear();
    data.clear();
    has_data = false;
    block_retry.reset();
    return any ? std::optional(std::move(event)) : std::nullopt;
  }

  std::size_t max_event_bytes;
  std::string buffer;
  std::string error_text;
  std::string type;
  std::string data;
  std::string id;
  bool has_data = false;
  bool finished = false;
  std::optional<std::int64_t> retry;
  std::optional<std::int64_t> block_retry;
};

// The LSP base protocol: Content-Length headers, a blank line, then that
// many bytes of JSON. Other headers pass by unread.
inline std::string frame_content_length(std::string_view body) {
  return std::format("Content-Length: {}\r\n\r\n{}", body.size(), body);
}

class ContentLengthDecoder {
public:
  static constexpr std::size_t DEFAULT_MAX_BODY = 64 * 1024 * 1024;
  static constexpr std::size_t MAX_HEADER = 8192;
  explicit ContentLengthDecoder(std::size_t max_body = DEFAULT_MAX_BODY)
      : max_body_bytes(max_body) {}

  void feed(std::string_view bytes) {
    if (error_text.empty())
      buffer.append(bytes);
  }

  std::optional<std::string> next() {
    if (!error_text.empty())
      return std::nullopt;
    const std::size_t end = buffer.find("\r\n\r\n");
    if (end == std::string::npos) {
      if (buffer.size() > MAX_HEADER)
        error_text = "header too long";
      return std::nullopt;
    }
    std::optional<std::size_t> length;
    std::size_t start = 0;
    while (start < end) {
      std::size_t stop = buffer.find("\r\n", start);
      if (stop == std::string::npos || stop > end)
        stop = end;
      const std::string_view line(buffer.data() + start, stop - start);
      const std::size_t colon = line.find(':');
      if (colon == std::string_view::npos) {
        error_text = "bad header";
        return std::nullopt;
      }
      if (lower(line.substr(0, colon)) == "content-length") {
        const auto value = parse_length(line.substr(colon + 1));
        if (!value)
          return std::nullopt;
        if (length && *length != *value) {
          error_text = "conflicting Content-Length";
          return std::nullopt;
        }
        length = value;
      }
      start = stop + 2;
    }
    if (!length) {
      error_text = "missing Content-Length";
      return std::nullopt;
    }
    if (buffer.size() < end + 4 + *length)
      return std::nullopt;
    std::string body = buffer.substr(end + 4, *length);
    buffer.erase(0, end + 4 + *length);
    return body;
  }

  [[nodiscard]] const std::string &error() const { return error_text; }
  [[nodiscard]] std::size_t buffered() const { return buffer.size(); }

private:
  static std::string lower(std::string_view value) {
    std::string out(value);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });
    return out;
  }
  std::optional<std::size_t> parse_length(std::string_view value) {
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
      value.remove_prefix(1);
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
      value.remove_suffix(1);
    if (value.empty()) {
      error_text = "bad Content-Length";
      return std::nullopt;
    }
    std::size_t out = 0;
    for (char c : value) {
      if (c < '0' || c > '9') {
        error_text = "bad Content-Length";
        return std::nullopt;
      }
      // Refused before the multiply, so a huge length can't wrap small.
      const std::size_t digit = static_cast<std::size_t>(c - '0');
      if (digit > max_body_bytes || out > (max_body_bytes - digit) / 10) {
        error_text = "message too large";
        return std::nullopt;
      }
      out = out * 10 + digit;
    }
    return out;
  }

  std::size_t max_body_bytes;
  std::string buffer;
  std::string error_text;
};

// One message per line, the way the MCP server already speaks. Empty lines
// carry nothing and are skipped.
inline std::optional<std::string> frame_newline(std::string_view body) {
  if (body.find_first_of("\r\n") != std::string_view::npos)
    return std::nullopt;
  return std::format("{}\n", body);
}

class NewlineDecoder {
public:
  static constexpr std::size_t DEFAULT_MAX_MESSAGE = 16 * 1024 * 1024;
  explicit NewlineDecoder(std::size_t max_message = DEFAULT_MAX_MESSAGE)
      : max_message_bytes(max_message) {}

  void feed(std::string_view bytes) {
    if (error_text.empty())
      buffer.append(bytes);
  }

  std::optional<std::string> next() {
    while (error_text.empty()) {
      const std::size_t end = buffer.find('\n');
      if (end == std::string::npos) {
        if (buffer.size() > max_message_bytes)
          error_text = "message too large";
        return std::nullopt;
      }
      if (end > max_message_bytes) {
        error_text = "message too large";
        return std::nullopt;
      }
      std::string line = buffer.substr(0, end);
      buffer.erase(0, end + 1);
      if (!line.empty() && line.back() == '\r')
        line.pop_back();
      if (!line.empty())
        return line;
    }
    return std::nullopt;
  }

  [[nodiscard]] const std::string &error() const { return error_text; }
  [[nodiscard]] std::size_t buffered() const { return buffer.size(); }

private:
  std::size_t max_message_bytes;
  std::string buffer;
  std::string error_text;
};

// Bounded reconnects with exponential backoff. Pure and deterministic, so
// a test can pin the curve; a host that wants jitter adds its own. A
// server's SSE retry field replaces the first delay.
struct ReconnectPolicy {
  int max_attempts = 5;
  std::int64_t initial_delay_ms = 1000;
  std::int64_t max_delay_ms = 60000;
  int multiplier = 2;

  [[nodiscard]] bool should_retry(int attempt) const {
    return attempt >= 1 && attempt <= max_attempts;
  }
  [[nodiscard]] std::optional<std::int64_t>
  delay_for(int attempt,
            std::optional<std::int64_t> server_retry_ms = {}) const {
    if (!should_retry(attempt))
      return std::nullopt;
    std::int64_t delay = server_retry_ms.value_or(initial_delay_ms);
    for (int i = 1; i < attempt && delay < max_delay_ms; ++i)
      delay *= multiplier < 1 ? 1 : multiplier;
    return std::clamp(delay, std::int64_t{0}, max_delay_ms);
  }
};

} // namespace stream
} // namespace afterhours
