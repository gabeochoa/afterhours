#pragma once

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "../base64.h"
#include "../core/hash.h"
#include "../core/string_helpers.h"

namespace afterhours::saves {

enum class EnvelopeStatus { Ok, Malformed, BadChecksum, UnsupportedVersion };

struct Envelope {
  std::int64_t written_at = 0; // epoch seconds; 0 means unknown
  std::string payload;         // arbitrary bytes, caller-owned format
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
  const auto feed = [&hash](std::string_view bytes) {
    hash = core_hash_update(
        hash, {reinterpret_cast<const std::uint8_t *>(bytes.data()),
               bytes.size()});
  };
  feed("afterhours-save/1\n");
  feed(std::to_string(written_at));
  feed("\n");
  feed(payload);
  return hash;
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

}

// One copy-pasteable line: afterhours-save/1 <written-at> <checksum> <base64>
inline std::string encode_envelope(std::string_view payload,
                                   std::int64_t written_at) {
  std::string out = "afterhours-save/1 ";
  out += std::to_string(written_at);
  out += ' ';
  out += std::format("{:016x}", detail::envelope_checksum(written_at, payload));
  out += ' ';
  out += payload.empty() ? "-" : base64_encode(payload);
  return out;
}

inline EnvelopeResult decode_envelope(std::string_view text) {
  text = trim(text);
  std::string_view fields[3];
  for (auto &field : fields) {
    const std::size_t at = text.find_first_of(" \t\r\n");
    if (at == std::string_view::npos)
      return {};
    field = text.substr(0, at);
    text = trim(text.substr(at));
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

// write_local runs only after decode succeeds; the caller owns storage.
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

// Unknown/backwards clocks give 0.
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

}
