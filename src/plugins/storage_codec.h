#pragma once


#include <charconv>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../core/hash.h"

namespace afterhours::storage {

enum class DecodeStatus { Ok, Migrated, Corrupt, TooNew };

inline const char *to_string(DecodeStatus status) {
  switch (status) {
  case DecodeStatus::Ok: return "Ok";
  case DecodeStatus::Migrated: return "Migrated";
  case DecodeStatus::Corrupt: return "Corrupt";
  case DecodeStatus::TooNew: return "TooNew";
  }
  return "Corrupt";
}

template <typename T> struct DecodeResult {
  DecodeStatus status = DecodeStatus::Corrupt;
  std::optional<T> value;
  int found_version = 0;
  int current_version = 0;
  // The envelope around the payload, which versions separately from it.
  // Envelope 2 carries a checksum and is the only thing encode writes.
  // Envelope 1 predates checksums and still reads, because refusing it
  // would throw away saves that are probably fine, but nothing verified
  // those bytes: checksum_verified stays false, and a caller who would
  // rather not trust them decides that from the result.
  int envelope_version = 0;
  bool checksum_verified = false;
  std::string message;

  [[nodiscard]] bool ok() const {
    return status == DecodeStatus::Ok || status == DecodeStatus::Migrated;
  }
  [[nodiscard]] bool migrated() const { return status == DecodeStatus::Migrated; }
};

namespace detail {
inline constexpr std::string_view MAGIC_PREFIX = "afterhours-storage-codec/";
inline constexpr std::string_view MAGIC = "afterhours-storage-codec/2";
inline constexpr int ENVELOPE_VERSION = 2;

inline std::optional<int> parse_version(std::string_view text) {
  if (text.empty()) return std::nullopt;
  int value = 0;
  const auto r = std::from_chars(text.data(), text.data() + text.size(), value);
  if (r.ec != std::errc{} || r.ptr != text.data() + text.size())
    return std::nullopt;
  return value;
}

// Corruption detection, not tamper evidence. FNV-1a 64 through core_hash,
// the hash canonical snapshots already use, so the library doesn't grow a
// third checksum for one more format. It covers the header and the version
// line as well as the payload, because a damaged version shouldn't get to
// report a save as too new or send it through the wrong migrations. Anyone
// who wants to change a save on purpose can recompute it in three lines, so
// don't sell it as protection against that.
inline std::uint64_t envelope_checksum(std::string_view header,
                                       std::string_view payload) {
  const std::string bytes = std::string(header) + std::string(payload);
  return core_hash(
      {reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size()});
}

inline std::string checksum_text(std::uint64_t checksum) {
  constexpr std::string_view digits = "0123456789abcdef";
  std::string out(16, '0');
  for (int i = 15; i >= 0; --i) {
    out[static_cast<std::size_t>(i)] = digits[checksum & 0xF];
    checksum >>= 4;
  }
  return out;
}

inline std::optional<std::uint64_t> parse_checksum(std::string_view text) {
  if (text.size() != 16) return std::nullopt;
  std::uint64_t value = 0;
  const auto r =
      std::from_chars(text.data(), text.data() + text.size(), value, 16);
  if (r.ec != std::errc{} || r.ptr != text.data() + text.size())
    return std::nullopt;
  return value;
}

struct Envelope {
  int envelope_version = 0;
  int version = 0;
  std::string_view payload;
  std::string_view error;
  bool too_new = false;
  bool checksum_verified = false;
};

// Envelope 2 is the magic line, the payload version, sixteen hex digits of
// checksum, then the payload verbatim. Envelope 1 simply lacks the checksum
// line, which is why the version lives in the magic: telling them apart by
// sniffing the third line would misread a v1 payload that starts with hex.
inline Envelope parse_envelope(std::string_view text) {
  Envelope env;
  const auto first = text.find('\n');
  const std::string_view magic =
      first == std::string_view::npos ? text : text.substr(0, first);
  if (!magic.starts_with(MAGIC_PREFIX)) {
    env.error = "not a storage-codec envelope";
    return env;
  }
  const auto envelope = parse_version(magic.substr(MAGIC_PREFIX.size()));
  if (!envelope || *envelope < 1) {
    env.error = "not a storage-codec envelope";
    return env;
  }
  env.envelope_version = *envelope;
  if (*envelope > ENVELOPE_VERSION) {
    // Written by a newer library. Calling it corrupt would be a lie about
    // the player's save, and its header may not even have these fields.
    env.too_new = true;
    env.error = "envelope version is newer than this build";
    return env;
  }
  if (first == std::string_view::npos) {
    env.error = "envelope has no payload separator";
    return env;
  }
  const auto rest = text.substr(first + 1);
  const auto second = rest.find('\n');
  if (second == std::string_view::npos) {
    env.error = "envelope has no payload separator";
    return env;
  }
  const auto found = parse_version(rest.substr(0, second));
  if (!found || *found < 1) {
    env.error = "envelope has a malformed version";
    return env;
  }
  env.version = *found;
  const auto body = rest.substr(second + 1);
  if (*envelope == 1) {
    env.payload = body;
    return env;
  }
  const auto third = body.find('\n');
  if (third == std::string_view::npos) {
    env.error = "envelope has no payload separator";
    return env;
  }
  const auto stored = parse_checksum(body.substr(0, third));
  if (!stored) {
    env.error = "envelope has a malformed checksum";
    return env;
  }
  env.payload = body.substr(third + 1);
  if (*stored !=
      envelope_checksum(text.substr(0, text.size() - body.size()), env.payload)) {
    env.error = "envelope checksum doesn't match";
    return env;
  }
  env.checksum_verified = true;
  return env;
}
}

// The payload version, or nothing when the envelope doesn't parse. A v2
// envelope that fails its checksum doesn't parse, so a version read out of
// damaged bytes never reaches a caller deciding what to do with a save.
inline std::optional<int> peek_version(std::string_view text) {
  const auto env = detail::parse_envelope(text);
  return env.error.empty() ? std::optional<int>(env.version) : std::nullopt;
}

template <typename T> class Codec {
public:
  using EncodeFn = std::function<std::string(const T &)>;
  using DecodeFn = std::function<std::optional<T>(std::string_view)>;
  using MigrationFn =
      std::function<std::optional<std::string>(std::string_view)>;

  Codec(int current_version, EncodeFn encode, DecodeFn decode)
      : version(current_version), encode_fn(std::move(encode)),
        decode_fn(std::move(decode)) {
    if (version < 1)
      throw std::invalid_argument("storage::Codec: version must be >= 1");
    if (!encode_fn || !decode_fn)
      throw std::invalid_argument("storage::Codec: encode/decode required");
  }

  Codec(int current_version, EncodeFn encode, DecodeFn decode,
        std::vector<MigrationFn> migrations)
      : Codec(current_version, std::move(encode), std::move(decode)) {
    for (size_t i = 0; i < migrations.size(); ++i)
      migration(static_cast<int>(i) + 1, std::move(migrations[i]));
  }

  Codec &migration(int from_version, MigrationFn fn) {
    if (from_version < 1 || from_version >= version)
      throw std::invalid_argument(
          "storage::Codec: migration source must be in [1, current)");
    if (!fn)
      throw std::invalid_argument("storage::Codec: empty migration");
    if (!migration_map.emplace(from_version, std::move(fn)).second)
      throw std::invalid_argument(
          "storage::Codec: duplicate migration for a version");
    return *this;
  }

  [[nodiscard]] int current_version() const { return version; }

  [[nodiscard]] std::string encode(const T &value) const {
    const std::string body = encode_fn(value);
    std::string header(detail::MAGIC);
    header += '\n';
    header += std::to_string(version);
    header += '\n';
    std::string out;
    out.reserve(header.size() + 17 + body.size());
    out += header;
    out += detail::checksum_text(detail::envelope_checksum(header, body));
    out += '\n';
    out += body;
    return out;
  }

  [[nodiscard]] DecodeResult<T> decode(std::string_view text) const {
    DecodeResult<T> result;
    result.current_version = version;

    const auto env = detail::parse_envelope(text);
    result.envelope_version = env.envelope_version;
    result.found_version = env.version;
    result.checksum_verified = env.checksum_verified;
    if (!env.error.empty()) {
      if (env.too_new) result.status = DecodeStatus::TooNew;
      result.message = std::string(env.error);
      return result;
    }
    std::string payload(env.payload);

    if (env.version > version) {
      result.status = DecodeStatus::TooNew;
      result.message = "stored version is newer than this build";
      return result;
    }

    for (int v = env.version; v < version; ++v) {
      const auto it = migration_map.find(v);
      if (it == migration_map.end()) {
        result.message =
            "no migration registered from version " + std::to_string(v);
        return result;
      }
      auto migrated = it->second(payload);
      if (!migrated) {
        result.message =
            "migration from version " + std::to_string(v) + " failed";
        return result;
      }
      payload = std::move(*migrated);
    }

    auto value = decode_fn(payload);
    if (!value) {
      result.message = "payload rejected by the current decoder";
      return result;
    }
    result.value = std::move(*value);
    result.status = env.version == version ? DecodeStatus::Ok
                                           : DecodeStatus::Migrated;
    return result;
  }

private:
  int version;
  EncodeFn encode_fn;
  DecodeFn decode_fn;
  std::map<int, MigrationFn> migration_map;
};

inline Codec<std::string> make_string_codec(
    int current_version,
    std::vector<Codec<std::string>::MigrationFn> migrations = {}) {
  return Codec<std::string>(
      current_version,
      [](const std::string &v) { return v; },
      [](std::string_view payload) {
        return std::optional<std::string>(std::string(payload));
      },
      std::move(migrations));
}

}
