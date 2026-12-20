#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace afterhours::redaction {

inline constexpr std::string_view MASK = "<redacted>";

namespace detail {

inline std::string lowered(std::string_view text) {
  std::string out(text);
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return out;
}

inline bool alnum(char c) {
  return std::isalnum(static_cast<unsigned char>(c)) != 0;
}

inline constexpr std::string_view WHOLE_LINE_KEYS[] = {"authorization",
                                                        "cookie"};
inline constexpr std::string_view VALUE_KEYS[] = {
    "password",    "passwd",       "access_token", "access-token",
    "oauth_token", "oauth-token",  "token",        "api_key",
    "api-key",     "apikey",       "client_secret", "client-secret",
    "private_key", "private-key",  "secret"};

using Span = std::pair<std::size_t, std::size_t>;

inline void key_spans(std::string_view text, const std::string &lower,
                      std::string_view key, bool whole_line,
                      std::vector<Span> &spans) {
  for (std::size_t pos = 0;
       (pos = lower.find(key, pos)) != std::string::npos;
       pos += key.size()) {
    if (pos && alnum(lower[pos - 1])) continue;
    std::size_t value = pos + key.size();
    // A quoted key, as JSON writes it: "password": "..."
    if (value < text.size() && (text[value] == '"' || text[value] == '\''))
      ++value;
    value = lower.find_first_not_of(" \t", value);
    if (value == std::string::npos ||
        (lower[value] != ':' && lower[value] != '='))
      continue;
    value = lower.find_first_not_of(" \t", value + 1);
    if (value == std::string::npos || lower[value] == '\n') continue;
    std::size_t end;
    if (text[value] == '"' || text[value] == '\'') {
      // Quoted values may hold spaces, so the quote ends them.
      const char quote = text[value++];
      end = value;
      while (end < text.size() && text[end] != quote && text[end] != '\n')
        end += (text[end] == '\\' && end + 1 < text.size()) ? 2 : 1;
      end = std::min(end, text.size());
    } else if (whole_line) {
      end = lower.find('\n', value);
      if (end == std::string::npos) end = text.size();
      while (end > value && (text[end - 1] == '\r' || text[end - 1] == ' '))
        --end;
    } else {
      end = lower.find_first_of(" \t\r\n&;\"'", value);
      if (end == std::string::npos) end = text.size();
    }
    if (end > value) spans.emplace_back(value, end);
  }
}

inline bool token_char(char c) { return alnum(c) || c == '-' || c == '_'; }

inline std::vector<Span> secret_spans(std::string_view text) {
  const std::string lower = lowered(text);
  std::vector<Span> spans;
  for (std::size_t pos = 0;
       (pos = lower.find("://", pos)) != std::string::npos; pos += 3) {
    const auto at = lower.find('@', pos + 3);
    const auto end = lower.find_first_of("/?# \t\r\n", pos + 3);
    if (at != std::string::npos && (end == std::string::npos || at < end) &&
        at > pos + 3)
      spans.emplace_back(pos + 3, at);
  }
  for (auto key : WHOLE_LINE_KEYS) key_spans(text, lower, key, true, spans);
  for (auto key : VALUE_KEYS) key_spans(text, lower, key, false, spans);

  for (std::string_view scheme : {"bearer", "basic"}) {
    for (std::size_t pos = 0;
         (pos = lower.find(scheme, pos)) != std::string::npos;
         pos += scheme.size()) {
      if ((pos && alnum(lower[pos - 1])) ||
          pos + scheme.size() >= text.size() ||
          lower[pos + scheme.size()] != ' ')
        continue;
      const auto value = lower.find_first_not_of(' ', pos + scheme.size());
      if (value == std::string::npos) continue;
      auto end = lower.find_first_of(" \t\r\n\"',;]", value);
      if (end == std::string::npos) end = text.size();
      if (end - value >= 8) spans.emplace_back(value, end);
    }
  }

  for (std::size_t pos = 0;
       (pos = text.find("eyJ", pos)) != std::string::npos; pos += 3) {
    if (pos && token_char(text[pos - 1])) continue;
    std::size_t end = pos;
    while (end < text.size() && (token_char(text[end]) || text[end] == '.'))
      ++end;
    while (end > pos && text[end - 1] == '.') --end;
    if (end - pos >= 12) spans.emplace_back(pos, end);
  }

  // Long opaque tokens, narrowed from hanabi's render-time rule: a log
  // still needs its paths, commit hashes, and symbol names.
  for (std::size_t i = 0; i < text.size();) {
    if (!token_char(text[i])) {
      ++i;
      continue;
    }
    std::size_t end = i;
    int digits = 0;
    bool upper = false, lower_case = false;
    while (end < text.size() && token_char(text[end])) {
      const char c = text[end++];
      digits += std::isdigit(static_cast<unsigned char>(c)) != 0;
      upper = upper || std::isupper(static_cast<unsigned char>(c));
      lower_case = lower_case || std::islower(static_cast<unsigned char>(c));
    }
    if (end - i >= 32 && digits >= 4 && upper && lower_case)
      spans.emplace_back(i, end);
    i = end;
  }
  return spans;
}

inline std::string apply(std::string_view text, std::vector<Span> spans) {
  std::sort(spans.begin(), spans.end());
  std::string safe;
  std::size_t cursor = 0;
  for (std::size_t i = 0; i < spans.size(); ++i) {
    auto [first, last] = spans[i];
    while (i + 1 < spans.size() && spans[i + 1].first <= last)
      last = std::max(last, spans[++i].second);
    if (last <= first || first < cursor) continue;
    safe.append(text.substr(cursor, first - cursor));
    safe += MASK;
    cursor = last;
  }
  safe.append(text.substr(cursor));
  return safe;
}

} // namespace detail

// Masks URL userinfo, auth and cookie headers, secret key values however
// they're quoted, JWTs, and long opaque tokens. The mask replaces the
// whole secret; no prefix or suffix survives.
[[nodiscard]] inline std::string redact(std::string_view text) {
  return detail::apply(text, detail::secret_spans(text));
}

// True when a field name ends in a secret key: user_password yes,
// token_count no.
[[nodiscard]] inline bool is_secret_key(std::string_view key) {
  const std::string lower = detail::lowered(key);
  const auto ends = [&](std::string_view secret) {
    return lower.size() >= secret.size() &&
           lower.compare(lower.size() - secret.size(), secret.size(),
                         secret) == 0 &&
           (lower.size() == secret.size() ||
            !detail::alnum(lower[lower.size() - secret.size() - 1]));
  };
  for (auto secret : detail::WHOLE_LINE_KEYS)
    if (ends(secret)) return true;
  for (auto secret : detail::VALUE_KEYS)
    if (ends(secret)) return true;
  return false;
}

struct RedactedCommand {
  std::string command;
  std::string output;
  std::string error;
};

// Arguments plus whatever the command printed. A secret flag takes its
// value from the next argument, and every secret found in the arguments
// is scrubbed from the output too, where a tool often echoes it bare.
[[nodiscard]] inline RedactedCommand
redact_command(std::span<const std::string> arguments, std::string output,
               std::string error) {
  static constexpr std::string_view FLAGS[] = {
      "--password", "--passwd",     "--token",      "--oauth-token",
      "--access-token", "--api-key", "--api_key",   "--client-secret",
      "--secret",   "--authorization", "--cookie",  "--private-key"};
  std::vector<std::string> secrets;
  std::vector<std::string> safe_arguments;
  bool secret_next = false;
  const auto remember = [&](std::string_view secret) {
    if (secret.empty()) return;
    secrets.emplace_back(secret);
    std::size_t at = 0;
    while (at < secret.size()) {
      const auto end = secret.find_first_of(" \t:/@?#", at);
      const auto part =
          secret.substr(at, end == std::string_view::npos
                                ? std::string_view::npos
                                : end - at);
      if (part.size() >= 4 && detail::lowered(part) != "bearer" &&
          detail::lowered(part) != "basic")
        secrets.emplace_back(part);
      if (end == std::string_view::npos) break;
      at = end + 1;
    }
  };
  for (const auto &argument : arguments) {
    if (secret_next) {
      remember(argument);
      safe_arguments.emplace_back(MASK);
    } else {
      const auto spans = detail::secret_spans(argument);
      for (auto [first, last] : spans)
        remember(std::string_view(argument).substr(first, last - first));
      safe_arguments.push_back(detail::apply(argument, spans));
    }
    const std::string lower = detail::lowered(argument);
    secret_next = std::find(std::begin(FLAGS), std::end(FLAGS), lower) !=
                  std::end(FLAGS);
  }
  std::sort(secrets.begin(), secrets.end());
  secrets.erase(std::unique(secrets.begin(), secrets.end()), secrets.end());
  std::sort(secrets.begin(), secrets.end(),
            [](const auto &a, const auto &b) { return a.size() > b.size(); });
  const auto scrub = [&](std::string value) {
    for (const auto &secret : secrets)
      for (std::size_t at = 0;
           !secret.empty() && (at = value.find(secret, at)) != std::string::npos;
           at += MASK.size())
        value.replace(at, secret.size(), MASK);
    return redact(value);
  };
  std::string command;
  for (const auto &argument : safe_arguments) {
    if (!command.empty()) command += ' ';
    command += argument;
  }
  return {scrub(std::move(command)), scrub(std::move(output)),
          scrub(std::move(error))};
}

} // namespace afterhours::redaction
