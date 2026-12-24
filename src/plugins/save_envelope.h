#pragma once

// A save file that can grow up: binary envelope, header-only preview,
// ordered migrations, and corrupt told apart from too-new.
//
// storage_codec is the text version of the migration idea, and it is the
// right tool for prefs. A world blob is binary, big, and listed in a slot
// picker that must not decode ten worlds to draw ten rows -- so this format
// puts a caller-owned header (slot name, day, playtime, thumbnail bytes,
// whatever the picker shows) in front of the payload, each with its own
// checksum, and preview() reads only that far.
//
//   save_envelope::Envelope saves(7);
//   saves.migration(5, [](save_envelope::Contents c) -> std::optional<...> {
//     ...; return c;
//   });
//   saves.save_file(path, header_bytes, world_blob);
//   auto row = saves.preview_file(path);   // header only, payload unread
//   auto loaded = saves.load_file(path);   // Ok | Migrated{from} | Corrupt | TooNew
//
// The payload is opaque: a world serializer (#571), zpp::bits, anything.
// Migrations are the game's, one per version step, and the same envelope
// serves a network snapshot that shares the blob. Checksums are FNV-1a:
// they catch a torn write and a flipped bit, they are not a signature.

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "files.h"

namespace afterhours::save_envelope {

using Bytes = std::vector<std::uint8_t>;

enum class Status { Missing, Ok, Migrated, Corrupt, TooNew };

struct Contents {
  Bytes header;
  Bytes payload;
};

struct Result {
  Status status = Status::Corrupt;
  int found_version = 0;
  Contents contents;
  std::string message;
  [[nodiscard]] bool ok() const {
    return status == Status::Ok || status == Status::Migrated;
  }
};

struct Preview {
  Status status = Status::Corrupt;
  int found_version = 0;
  Bytes header;
  std::uint64_t payload_size = 0;
  std::string message;
  // TooNew still previews: a slot picker should show the save it cannot load.
  [[nodiscard]] bool has_header() const {
    return status == Status::Ok || status == Status::Migrated ||
           status == Status::TooNew;
  }
};

inline std::uint64_t checksum(std::span<const std::uint8_t> bytes) {
  std::uint64_t h = 1469598103934665603ull;
  for (std::uint8_t b : bytes) {
    h ^= b;
    h *= 1099511628211ull;
  }
  return h;
}

class Envelope {
 public:
  using MigrationFn = std::function<std::optional<Contents>(Contents)>;
  static constexpr size_t kPrefix = 48;
  static constexpr std::uint32_t kMaxHeader = 1024 * 1024;

  // game_id is hashed into the prefix: another game's save at the same
  // version is refused by name, not decoded into this world.
  explicit Envelope(int current_version, std::string game_id = {})
      : version_(current_version),
        game_(checksum(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t *>(game_id.data()),
            game_id.size()))) {
    if (version_ < 1)
      throw std::invalid_argument("save_envelope: version must be >= 1");
  }

  Envelope &migration(int from_version, MigrationFn fn) {
    if (from_version < 1 || from_version >= version_ || !fn)
      throw std::invalid_argument(
          "save_envelope: migration source must be in [1, current)");
    if (!migrations_.emplace(from_version, std::move(fn)).second)
      throw std::invalid_argument("save_envelope: duplicate migration");
    return *this;
  }
  [[nodiscard]] int version() const { return version_; }
  // Input boundary: a header claiming a terabyte world is corrupt, and
  // load_file refuses it before reading the file into memory.
  std::uint64_t max_payload = 256ull * 1024 * 1024;

  [[nodiscard]] Bytes encode(const Bytes &header,
                             const Bytes &payload) const {
    return encode_at(version_, header, payload, game_);
  }
  // For tests and tools that must write an old save on purpose.
  [[nodiscard]] static Bytes encode_at(int version, const Bytes &header,
                                       const Bytes &payload,
                                       std::uint64_t game = 1469598103934665603ull) {
    Bytes out{'A', 'F', 'H', 'S', 'A', 'V', 'E', 1};
    auto put = [&](std::uint64_t v, int n) {
      for (int i = 0; i < n; ++i) out.push_back(std::uint8_t(v >> (8 * i)));
    };
    put(static_cast<std::uint32_t>(version), 4);
    put(header.size(), 4);
    put(payload.size(), 8);
    put(checksum(header), 8);
    put(checksum(payload), 8);
    put(game, 8);
    out.insert(out.end(), header.begin(), header.end());
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
  }

  [[nodiscard]] Preview preview(std::span<const std::uint8_t> bytes) const {
    Preview out;
    const auto prefix = parse_prefix(bytes, out.message);
    if (!prefix)
      return out;
    if (prefix->game != game_) {
      out.message = "save belongs to another game";
      return out;
    }
    out.found_version = prefix->version;
    out.payload_size = prefix->payload_size;
    if (prefix->payload_size > max_payload) {
      out.message = "save payload is larger than this game allows";
      return out;
    }
    if (bytes.size() < kPrefix + prefix->header_size) {
      out.message = "save is truncated inside its header";
      return out;
    }
    out.header.assign(bytes.begin() + kPrefix,
                      bytes.begin() + kPrefix + prefix->header_size);
    if (checksum(out.header) != prefix->header_checksum) {
      out.header.clear();
      out.message = "save header checksum does not match";
      return out;
    }
    // Ok here means the header is readable; found_version says whether
    // loading it will migrate. Migrated is decode's word, after the chain ran.
    out.status = prefix->version > version_ ? Status::TooNew : Status::Ok;
    return out;
  }

  [[nodiscard]] Result decode(std::span<const std::uint8_t> bytes) const {
    Result out;
    const Preview head = preview(bytes);
    out.found_version = head.found_version;
    if (head.status == Status::Corrupt || head.status == Status::Missing) {
      out.message = head.message;
      return out;
    }
    if (head.status == Status::TooNew) {
      out.status = Status::TooNew;
      out.contents.header = head.header;
      out.message = "save is from a newer build";
      return out;
    }
    const auto prefix = parse_prefix(bytes, out.message);
    const size_t payload_at = kPrefix + prefix->header_size;
    if (bytes.size() != payload_at + prefix->payload_size) {
      out.message = bytes.size() < payload_at + prefix->payload_size
                        ? "save payload is truncated"
                        : "save has trailing bytes";
      return out;
    }
    Contents contents{head.header,
                      Bytes(bytes.begin() + payload_at, bytes.end())};
    if (checksum(contents.payload) != prefix->payload_checksum) {
      out.message = "save payload checksum does not match";
      return out;
    }
    for (int v = prefix->version; v < version_; ++v) {
      const auto it = migrations_.find(v);
      if (it == migrations_.end()) {
        out.message = "no migration from version " + std::to_string(v);
        return out;
      }
      auto migrated = it->second(std::move(contents));
      if (!migrated) {
        out.message = "migration from version " + std::to_string(v) +
                      " rejected the save";
        return out;
      }
      contents = std::move(*migrated);
    }
    out.status = prefix->version == version_ ? Status::Ok : Status::Migrated;
    out.contents = std::move(contents);
    return out;
  }

  // Reads the prefix and the header, never the world.
  [[nodiscard]] Preview
  preview_file(const std::filesystem::path &path) const {
    std::ifstream in(path, std::ios::binary);
    if (!in)
      return {Status::Missing, 0, {}, 0, "no save file"};
    Bytes bytes(kPrefix);
    in.read(reinterpret_cast<char *>(bytes.data()), kPrefix);
    bytes.resize(static_cast<size_t>(in.gcount()));
    std::string message;
    const auto prefix = parse_prefix(bytes, message);
    if (!prefix)
      return {Status::Corrupt, 0, {}, 0, message};
    bytes.resize(kPrefix + prefix->header_size);
    in.read(reinterpret_cast<char *>(bytes.data() + kPrefix),
            prefix->header_size);
    bytes.resize(kPrefix + static_cast<size_t>(in.gcount()));
    return preview(bytes);
  }

  [[nodiscard]] Result load_file(const std::filesystem::path &path) const {
    const Preview head = preview_file(path);
    if (head.status == Status::Missing || head.status == Status::Corrupt)
      return {head.status, head.found_version, {}, head.message};
    std::ifstream in(path, std::ios::binary);
    if (!in)
      return {Status::Missing, 0, {}, "no save file"};
    const Bytes bytes{std::istreambuf_iterator<char>(in),
                      std::istreambuf_iterator<char>()};
    return decode(bytes);
  }

  bool save_file(const std::filesystem::path &path, const Bytes &header,
                 const Bytes &payload) const {
    const Bytes bytes = encode(header, payload);
    return files::write_string_atomic(
        path, std::string(bytes.begin(), bytes.end()));
  }

 private:
  struct Prefix {
    int version = 0;
    std::uint32_t header_size = 0;
    std::uint64_t payload_size = 0;
    std::uint64_t header_checksum = 0;
    std::uint64_t payload_checksum = 0;
    std::uint64_t game = 0;
  };
  static std::optional<Prefix> parse_prefix(std::span<const std::uint8_t> b,
                                            std::string &message) {
    static constexpr std::uint8_t kMagic[8] = {'A', 'F', 'H', 'S',
                                                'A', 'V', 'E', 1};
    if (b.size() < kPrefix || std::memcmp(b.data(), kMagic, 8) != 0) {
      message = "not a save envelope";
      return std::nullopt;
    }
    auto get = [&](size_t at, int n) {
      std::uint64_t v = 0;
      for (int i = 0; i < n; ++i) v |= std::uint64_t(b[at + i]) << (8 * i);
      return v;
    };
    Prefix p;
    p.version = static_cast<int>(get(8, 4));
    p.header_size = static_cast<std::uint32_t>(get(12, 4));
    p.payload_size = get(16, 8);
    p.header_checksum = get(24, 8);
    p.payload_checksum = get(32, 8);
    p.game = get(40, 8);
    if (p.version < 1 || p.header_size > kMaxHeader) {
      message = "save prefix is not plausible";
      return std::nullopt;
    }
    return p;
  }

  int version_;
  std::uint64_t game_;
  std::map<int, MigrationFn> migrations_;
};

} // namespace afterhours::save_envelope
