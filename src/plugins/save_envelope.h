#pragma once

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "../core/hash.h"

namespace afterhours::saves {

inline std::string base64_encode(std::string_view data) {
  static constexpr std::string_view ALPHABET =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((data.size() + 2) / 3 * 4);
  for (std::size_t i = 0; i < data.size(); i += 3) {
    const std::size_t remain = data.size() - i;
    std::uint32_t v =
        static_cast<std::uint32_t>(static_cast<unsigned char>(data[i])) << 16;
    if (remain > 1)
      v |= static_cast<std::uint32_t>(static_cast<unsigned char>(data[i + 1]))
           << 8;
    if (remain > 2)
      v |= static_cast<unsigned char>(data[i + 2]);
    out.push_back(ALPHABET[(v >> 18) & 63]);
    out.push_back(ALPHABET[(v >> 12) & 63]);
    out.push_back(remain > 1 ? ALPHABET[(v >> 6) & 63] : '=');
    out.push_back(remain > 2 ? ALPHABET[v & 63] : '=');
  }
  return out;
}

// Whitespace is ignored so a pasted, line-wrapped copy still decodes.
inline std::optional<std::string> base64_decode(std::string_view text) {
  std::string cleaned;
  cleaned.reserve(text.size());
  for (char c : text)
    if (c != ' ' && c != '\n' && c != '\r' && c != '\t')
      cleaned.push_back(c);
  if (cleaned.empty())
    return std::string{};
  if (cleaned.size() % 4 != 0)
    return std::nullopt;
  auto value_of = [](char c) -> int {
    if (c >= 'A' && c <= 'Z')
      return c - 'A';
    if (c >= 'a' && c <= 'z')
      return c - 'a' + 26;
    if (c >= '0' && c <= '9')
      return c - '0' + 52;
    if (c == '+')
      return 62;
    if (c == '/')
      return 63;
    return -1;
  };
  std::string out;
  out.reserve(cleaned.size() / 4 * 3);
  for (std::size_t i = 0; i < cleaned.size(); i += 4) {
    const bool last = i + 4 == cleaned.size();
    const int pad = cleaned[i + 3] == '=' ? (cleaned[i + 2] == '=' ? 2 : 1) : 0;
    if ((pad > 0 && !last) || cleaned[i] == '=' || cleaned[i + 1] == '=' ||
        (pad == 0 && cleaned[i + 2] == '='))
      return std::nullopt;
    std::uint32_t v = 0;
    for (int k = 0; k < 4; k++) {
      const char c = cleaned[i + static_cast<std::size_t>(k)];
      const int value = c == '=' ? 0 : value_of(c);
      if (value < 0)
        return std::nullopt;
      v = (v << 6) | static_cast<std::uint32_t>(value);
    }
    // The bits padding replaces must be zero, or two spellings decode alike.
    if ((pad == 1 && (v & 0xFF) != 0) || (pad == 2 && (v & 0xFFFF) != 0))
      return std::nullopt;
    out.push_back(static_cast<char>((v >> 16) & 0xFF));
    if (pad < 2)
      out.push_back(static_cast<char>((v >> 8) & 0xFF));
    if (pad < 1)
      out.push_back(static_cast<char>(v & 0xFF));
  }
  return out;
}

enum class EnvelopeStatus { Ok, Malformed, BadChecksum, UnsupportedVersion };

struct Envelope {
  std::int64_t written_at = 0; // epoch seconds; 0 means unknown
  std::string payload;         // arbitrary bytes, caller-owned format
  bool operator==(const Envelope &) const = default;
};

struct EnvelopeResult {
  EnvelopeStatus status = EnvelopeStatus::Malformed;
  std::optional<Envelope> envelope;
  [[nodiscard]] bool ok() const { return status == EnvelopeStatus::Ok; }
};

namespace detail {
// FNV-1a via core_hash's constants: corruption detection, not tamper proof.
inline std::uint64_t envelope_checksum(std::int64_t written_at,
                                       std::string_view payload) {
  std::uint64_t hash = CORE_HASH_OFFSET_BASIS;
  auto feed = [&hash](std::string_view bytes) {
    for (unsigned char c : bytes) {
      hash ^= c;
      hash *= CORE_HASH_PRIME;
    }
  };
  feed("afterhours-save/1\n");
  feed(std::to_string(written_at));
  feed("\n");
  feed(payload);
  return hash;
}

inline std::string hex64(std::uint64_t value) {
  static constexpr std::string_view DIGITS = "0123456789abcdef";
  std::string out(16, '0');
  for (int i = 15; i >= 0; i--) {
    out[static_cast<std::size_t>(i)] = DIGITS[value & 0xF];
    value >>= 4;
  }
  return out;
}

template <typename T>
std::optional<T> parse_number(std::string_view text, int base = 10) {
  T value{};
  if (text.empty())
    return std::nullopt;
  const auto result =
      std::from_chars(text.data(), text.data() + text.size(), value, base);
  if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
    return std::nullopt;
  return value;
}

inline std::string_view trim(std::string_view text) {
  while (!text.empty() &&
         (text.front() == ' ' || text.front() == '\n' || text.front() == '\r' ||
          text.front() == '\t'))
    text.remove_prefix(1);
  while (!text.empty() &&
         (text.back() == ' ' || text.back() == '\n' || text.back() == '\r' ||
          text.back() == '\t'))
    text.remove_suffix(1);
  return text;
}
} // namespace detail

// One copy-pasteable line: afterhours-save/1 <written-at> <checksum> <base64>
// The checksum covers the stamp too, so editing either half is refused.
inline std::string encode_envelope(std::string_view payload,
                                   std::int64_t written_at) {
  std::string out = "afterhours-save/1 ";
  out += std::to_string(written_at);
  out += ' ';
  out += detail::hex64(detail::envelope_checksum(written_at, payload));
  out += ' ';
  out += payload.empty() ? "-" : base64_encode(payload);
  return out;
}

inline EnvelopeResult decode_envelope(std::string_view text) {
  text = detail::trim(text);
  std::string_view fields[3];
  for (auto &field : fields) {
    const std::size_t at = text.find_first_of(" \t\r\n");
    if (at == std::string_view::npos)
      return {};
    field = text.substr(0, at);
    text = detail::trim(text.substr(at));
  }
  if (text.empty())
    return {};
  constexpr std::string_view PREFIX = "afterhours-save/";
  if (!fields[0].starts_with(PREFIX))
    return {};
  const auto version =
      detail::parse_number<int>(fields[0].substr(PREFIX.size()));
  if (!version || *version < 1)
    return {};
  if (*version != 1)
    return {EnvelopeStatus::UnsupportedVersion, std::nullopt};
  const auto written_at = detail::parse_number<std::int64_t>(fields[1]);
  const auto checksum = fields[2].size() == 16
                            ? detail::parse_number<std::uint64_t>(fields[2], 16)
                            : std::nullopt;
  if (!written_at || !checksum)
    return {};
  auto payload = text == "-" ? std::optional<std::string>(std::string{})
                             : base64_decode(text);
  if (!payload)
    return {};
  if (detail::envelope_checksum(*written_at, *payload) != *checksum)
    return {EnvelopeStatus::BadChecksum, std::nullopt};
  return {EnvelopeStatus::Ok, Envelope{*written_at, std::move(*payload)}};
}

enum class RestoreStatus {
  Ok,
  Malformed,
  BadChecksum,
  UnsupportedVersion,
  DecodeFailed,
  WriteFailed
};

// decode builds and validates the replacement; write_local runs only after
// it succeeds, so a bad import can't replace the save already on disk.
// write_local is the caller's because local means a file natively and a
// storage key on the web.
template <typename Decode, typename WriteLocal>
RestoreStatus restore_envelope(std::string_view text, Decode &&decode,
                               WriteLocal &&write_local) {
  const EnvelopeResult result = decode_envelope(text);
  if (result.status == EnvelopeStatus::BadChecksum)
    return RestoreStatus::BadChecksum;
  if (result.status == EnvelopeStatus::UnsupportedVersion)
    return RestoreStatus::UnsupportedVersion;
  if (!result.ok())
    return RestoreStatus::Malformed;
  if (!decode(*result.envelope))
    return RestoreStatus::DecodeFailed;
  return write_local(*result.envelope) ? RestoreStatus::Ok
                                       : RestoreStatus::WriteFailed;
}

// Elapsed seconds for offline progress, clamped to [0, max_seconds]. An
// unknown stamp, a clock that moved backwards, or no allowance all give 0;
// what an hour away is worth stays the game's call.
inline std::int64_t clamped_elapsed_seconds(std::int64_t written_at,
                                            std::int64_t now,
                                            std::int64_t max_seconds) {
  if (written_at <= 0 || now <= written_at || max_seconds <= 0)
    return 0;
  const std::uint64_t elapsed = static_cast<std::uint64_t>(now) -
                                static_cast<std::uint64_t>(written_at);
  return static_cast<std::int64_t>(
      std::min(elapsed, static_cast<std::uint64_t>(max_seconds)));
}

} // namespace afterhours::saves
