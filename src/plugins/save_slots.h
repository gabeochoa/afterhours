#pragma once

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../core/hash.h"
#include "files.h"

namespace afterhours::saves {

// What a slot list needs, kept apart from the payload so listing never
// decodes a world. The thumbnail is opaque bytes (usually a PNG) and the
// numbers are whatever the game shows beside a name: days, coins, stars.
struct SaveHeader {
  std::string display_name;
  std::string summary;
  std::int64_t written_at = 0; // epoch seconds; 0 means unknown
  std::int64_t playtime_seconds = 0;
  std::map<std::string, std::int64_t, std::less<>> numbers;
  std::string thumbnail;
  std::uint64_t sequence = 0;     // autosaves only, set by the store
  std::uint64_t payload_size = 0; // set by the store
  bool operator==(const SaveHeader &) const = default;
};

// Present means the header decoded and a payload file sits beside it.
// The payload itself isn't read until load, which is the point.
enum class SlotState { Empty, Present, Corrupt };

struct SlotInfo {
  int slot = 0; // 1-based
  SlotState state = SlotState::Empty;
  std::optional<SaveHeader> header;
};

struct AutosaveInfo {
  std::uint64_t sequence = 0;
  SlotState state = SlotState::Corrupt;
  std::optional<SaveHeader> header;
};

struct LoadedSave {
  SaveHeader header;
  std::string payload;
};

namespace detail {
inline constexpr std::size_t SLOT_MAX_TEXT = 4096;
inline constexpr std::size_t SLOT_MAX_THUMBNAIL = 4u << 20;
inline constexpr std::size_t SLOT_MAX_HEADER_FILE = 5u << 20;

inline void slot_append_u64(std::string &out, std::uint64_t value) {
  for (int i = 0; i < 8; i++)
    out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
}
inline void slot_append_field(std::string &out, std::string_view field) {
  slot_append_u64(out, field.size());
  out.append(field);
}
inline std::uint64_t slot_hash(std::string_view bytes) {
  return core_hash({reinterpret_cast<const std::uint8_t *>(bytes.data()),
                    bytes.size()});
}

inline bool slot_header_fits(const SaveHeader &header) {
  if (header.display_name.size() > SLOT_MAX_TEXT ||
      header.summary.size() > SLOT_MAX_TEXT ||
      header.thumbnail.size() > SLOT_MAX_THUMBNAIL ||
      header.numbers.size() > 64)
    return false;
  for (const auto &[key, value] : header.numbers) {
    (void)value;
    if (key.empty() || key.size() > 128)
      return false;
  }
  return true;
}

inline std::string slot_encode_header(const SaveHeader &header,
                                      std::string_view payload) {
  std::string out = "afterhours-save-header/1\n";
  slot_append_u64(out, header.sequence);
  slot_append_u64(out, std::bit_cast<std::uint64_t>(header.written_at));
  slot_append_u64(out, std::bit_cast<std::uint64_t>(header.playtime_seconds));
  slot_append_u64(out, payload.size());
  slot_append_u64(out, slot_hash(payload));
  slot_append_field(out, header.display_name);
  slot_append_field(out, header.summary);
  slot_append_u64(out, header.numbers.size());
  for (const auto &[key, value] : header.numbers) {
    slot_append_field(out, key);
    slot_append_u64(out, std::bit_cast<std::uint64_t>(value));
  }
  slot_append_field(out, header.thumbnail);
  slot_append_u64(out, slot_hash(out));
  return out;
}

struct SlotReader {
  std::string_view bytes;
  std::size_t at = 0;
  std::optional<std::uint64_t> u64() {
    if (bytes.size() - at < 8)
      return std::nullopt;
    std::uint64_t value = 0;
    for (int i = 0; i < 8; i++)
      value |= static_cast<std::uint64_t>(
                   static_cast<unsigned char>(bytes[at + i]))
               << (8 * i);
    at += 8;
    return value;
  }
  std::optional<std::int64_t> i64() {
    const auto value = u64();
    return value ? std::optional(std::bit_cast<std::int64_t>(*value))
                 : std::nullopt;
  }
  std::optional<std::string> field(std::size_t cap) {
    const auto size = u64();
    if (!size || *size > cap || *size > bytes.size() - at)
      return std::nullopt;
    std::string out(bytes.substr(at, static_cast<std::size_t>(*size)));
    at += static_cast<std::size_t>(*size);
    return out;
  }
};

struct SlotHeaderFile {
  SaveHeader header;
  std::uint64_t payload_checksum = 0;
};

inline std::optional<SlotHeaderFile> slot_decode_header(std::string_view bytes) {
  constexpr std::string_view MAGIC = "afterhours-save-header/1\n";
  if (!bytes.starts_with(MAGIC) || bytes.size() < MAGIC.size() + 8)
    return std::nullopt;
  SlotReader trailer{bytes, bytes.size() - 8};
  if (trailer.u64() != slot_hash(bytes.substr(0, bytes.size() - 8)))
    return std::nullopt;
  SlotReader in{bytes.substr(0, bytes.size() - 8), MAGIC.size()};
  SlotHeaderFile out;
  const auto sequence = in.u64();
  const auto written_at = in.i64();
  const auto playtime = in.i64();
  const auto payload_size = in.u64();
  const auto checksum = in.u64();
  auto display_name = in.field(SLOT_MAX_TEXT);
  auto summary = in.field(SLOT_MAX_TEXT);
  const auto count = in.u64();
  if (!sequence || !written_at || !playtime || !payload_size || !checksum ||
      !display_name || !summary || !count || *count > 64)
    return std::nullopt;
  std::map<std::string, std::int64_t, std::less<>> numbers;
  for (std::uint64_t i = 0; i < *count; i++) {
    auto key = in.field(128);
    const auto value = in.i64();
    if (!key || key->empty() || !value ||
        !numbers.emplace(*key, *value).second)
      return std::nullopt;
  }
  auto thumbnail = in.field(SLOT_MAX_THUMBNAIL);
  if (!thumbnail || in.at != in.bytes.size())
    return std::nullopt;
  out.header = {std::move(*display_name),
                std::move(*summary),
                *written_at,
                *playtime,
                std::move(numbers),
                std::move(*thumbnail),
                *sequence,
                *payload_size};
  out.payload_checksum = *checksum;
  return out;
}

// Straight from disk, never the virtual-file callbacks: an asset pack
// shouldn't be able to invent a save or hide a real one.
inline std::optional<std::string> slot_read_file(const std::filesystem::path &path,
                                                 std::uint64_t cap) {
  std::error_code ec;
  const std::uint64_t size = std::filesystem::file_size(path, ec);
  if (ec || size > cap)
    return std::nullopt;
  std::ifstream in(path, std::ios::binary);
  if (!in)
    return std::nullopt;
  std::string bytes(static_cast<std::size_t>(size), '\0');
  in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  if (in.gcount() != static_cast<std::streamsize>(bytes.size()) || in.bad())
    return std::nullopt;
  return bytes;
}
} // namespace detail

// Manual slots plus rotating autosaves as data, leaving the screen to the
// game. Each save is a header file and a payload file written as one file
// group, so a kill partway reloads the previous pair or the new pair after
// the journal replays. Every call recovers its journal first, and a journal
// that can't be trusted makes the save read as corrupt rather than guess.
// One process should own a root at a time, the same promise file groups make.
class SaveSlots {
public:
  SaveSlots(std::filesystem::path root, int slot_count = 8,
            int autosave_keep = 3)
      : root(std::move(root)), slot_count(slot_count),
        autosave_keep(autosave_keep) {}

  bool write_slot(int slot, SaveHeader header, std::string_view payload) {
    if (!valid_slot(slot) || !detail::slot_header_fits(header))
      return false;
    header.sequence = 0;
    header.payload_size = payload.size();
    return write_pair(slot_stem(slot), slot_stem(slot) + ".afh-journal",
                      header, payload);
  }

  std::vector<SlotInfo> list_slots() {
    std::vector<SlotInfo> out;
    for (int slot = 1; valid_slot(slot); slot++) {
      SlotInfo info{slot, SlotState::Empty, std::nullopt};
      if (!recover(slot_stem(slot) + ".afh-journal"))
        info.state = SlotState::Corrupt;
      else if (const auto found = inspect(slot_stem(slot), 0)) {
        info.state = found->first;
        if (found->second)
          info.header = found->second->header;
      }
      out.push_back(std::move(info));
    }
    return out;
  }

  std::optional<LoadedSave> load_slot(int slot) {
    if (!valid_slot(slot) || !recover(slot_stem(slot) + ".afh-journal"))
      return std::nullopt;
    return load_pair(slot_stem(slot), 0);
  }

  // The journal goes first, or recovery would resurrect the deleted pair.
  bool delete_slot(int slot) {
    if (!valid_slot(slot))
      return false;
    std::error_code ec;
    std::filesystem::remove(root / (slot_stem(slot) + ".afh-journal"), ec);
    if (ec)
      return false;
    std::filesystem::remove(root / (slot_stem(slot) + ".header"), ec);
    ec.clear();
    std::filesystem::remove(root / (slot_stem(slot) + ".payload"), ec);
    ec.clear();
    const bool header_gone =
        !std::filesystem::exists(root / (slot_stem(slot) + ".header"), ec);
    ec.clear();
    return header_gone &&
           !std::filesystem::exists(root / (slot_stem(slot) + ".payload"), ec);
  }

  bool write_autosave(SaveHeader header, std::string_view payload) {
    if (autosave_keep < 1 || !detail::slot_header_fits(header) ||
        !recover(AUTOSAVE_JOURNAL))
      return false;
    const std::set<std::uint64_t> known = autosave_sequences();
    const std::uint64_t sequence = known.empty() ? 1 : *known.rbegin() + 1;
    if (sequence == 0)
      return false;
    header.sequence = sequence;
    header.payload_size = payload.size();
    if (!write_pair(autosave_stem(sequence), AUTOSAVE_JOURNAL, header, payload))
      return false;
    prune_autosaves();
    return true;
  }

  // Newest first, corrupt entries included so a UI can say so.
  std::vector<AutosaveInfo> list_autosaves() {
    if (!recover(AUTOSAVE_JOURNAL))
      return {{0, SlotState::Corrupt, std::nullopt}};
    std::vector<AutosaveInfo> out;
    for (const std::uint64_t sequence : autosave_sequences()) {
      AutosaveInfo info{sequence, SlotState::Corrupt, std::nullopt};
      if (const auto found = inspect(autosave_stem(sequence), sequence)) {
        info.state = found->first;
        if (found->second)
          info.header = found->second->header;
      }
      out.push_back(std::move(info));
    }
    std::reverse(out.begin(), out.end());
    return out;
  }

  // Newest usable autosave, skipping pairs whose header or payload broke.
  std::optional<LoadedSave> load_latest_autosave() {
    if (!recover(AUTOSAVE_JOURNAL))
      return std::nullopt;
    const std::set<std::uint64_t> known = autosave_sequences();
    for (auto it = known.rbegin(); it != known.rend(); ++it)
      if (auto loaded = load_pair(autosave_stem(*it), *it))
        return loaded;
    return std::nullopt;
  }

private:
  static constexpr const char *AUTOSAVE_JOURNAL = "autosave.afh-journal";

  bool valid_slot(int slot) const {
    return slot >= 1 && slot <= slot_count && slot_count <= 999;
  }
  static std::string slot_stem(int slot) {
    return std::format("slot_{:02d}", slot);
  }
  static std::string autosave_stem(std::uint64_t sequence) {
    return std::format("autosave_{:06d}", sequence);
  }

  bool recover(const std::string &journal) {
    const auto status = files::recover_file_group(root / journal);
    return status == files::FileGroupRecovery::Clean ||
           status == files::FileGroupRecovery::Recovered;
  }

  bool write_pair(const std::string &stem, const std::string &journal,
                  const SaveHeader &header, std::string_view payload) {
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    if (ec)
      return false;
    return files::write_file_group(
        root / journal,
        {{root / (stem + ".header"), detail::slot_encode_header(header, payload)},
         {root / (stem + ".payload"), std::string(payload)}});
  }

  // Nullopt when neither half exists; a lone half is a broken pair.
  std::optional<std::pair<SlotState, std::optional<detail::SlotHeaderFile>>>
  inspect(const std::string &stem, std::uint64_t sequence) {
    std::error_code ec;
    const bool header_there =
        std::filesystem::is_regular_file(root / (stem + ".header"), ec);
    ec.clear();
    const bool payload_there =
        std::filesystem::is_regular_file(root / (stem + ".payload"), ec);
    if (!header_there && !payload_there)
      return std::nullopt;
    if (!header_there || !payload_there)
      return std::pair{SlotState::Corrupt, std::nullopt};
    const auto bytes = detail::slot_read_file(root / (stem + ".header"),
                                               detail::SLOT_MAX_HEADER_FILE);
    const auto decoded =
        bytes ? detail::slot_decode_header(*bytes) : std::nullopt;
    if (!decoded || decoded->header.sequence != sequence)
      return std::pair{SlotState::Corrupt, std::nullopt};
    return std::pair{SlotState::Present, decoded};
  }

  std::optional<LoadedSave> load_pair(const std::string &stem, std::uint64_t sequence) {
    const auto found = inspect(stem, sequence);
    if (!found || !found->second)
      return std::nullopt;
    const auto payload = detail::slot_read_file(root / (stem + ".payload"),
                                                 found->second->header.payload_size);
    if (!payload || payload->size() != found->second->header.payload_size ||
        detail::slot_hash(*payload) != found->second->payload_checksum)
      return std::nullopt;
    return LoadedSave{found->second->header, *payload};
  }

  // Names carry the sequence, so a corrupt header still holds its place
  // in the rotation instead of being overwritten as if it never existed.
  std::set<std::uint64_t> autosave_sequences() {
    std::set<std::uint64_t> out;
    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(root, ec)) {
      const std::string name = entry.path().filename().string();
      if (!name.starts_with("autosave_") ||
          (!name.ends_with(".header") && !name.ends_with(".payload")))
        continue;
      const std::string_view digits =
          std::string_view(name).substr(9, name.rfind('.') - 9);
      std::uint64_t sequence = 0;
      const auto parsed = std::from_chars(
          digits.data(), digits.data() + digits.size(), sequence);
      if (parsed.ec == std::errc{} &&
          parsed.ptr == digits.data() + digits.size() && sequence > 0)
        out.insert(sequence);
    }
    return out;
  }

  void prune_autosaves() {
    std::set<std::uint64_t> known = autosave_sequences();
    std::error_code ec;
    while (known.size() > static_cast<std::size_t>(autosave_keep)) {
      const std::string stem = autosave_stem(*known.begin());
      std::filesystem::remove(root / (stem + ".header"), ec);
      ec.clear();
      std::filesystem::remove(root / (stem + ".payload"), ec);
      ec.clear();
      known.erase(known.begin());
    }
  }

  std::filesystem::path root;
  int slot_count;
  int autosave_keep;
};

} // namespace afterhours::saves
