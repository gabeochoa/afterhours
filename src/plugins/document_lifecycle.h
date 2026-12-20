#pragma once

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../core/hash.h"
#include "../local_time.h"
#include "files.h"

namespace afterhours::documents {

// Dirty comes from the buffer's own version, so an edit site has nothing
// to remember to set. A recovered document has no saved version at all.
struct SavedVersion {
  explicit SavedVersion(std::uint64_t version = 0) : saved(version) {}
  [[nodiscard]] bool dirty(std::uint64_t version) const {
    return !saved || *saved != version;
  }
  void mark_saved(std::uint64_t version) { saved = version; }
  void mark_unsaved() { saved.reset(); }
  [[nodiscard]] std::optional<std::uint64_t> saved_version() const {
    return saved;
  }

private:
  std::optional<std::uint64_t> saved;
};

namespace detail {
inline std::filesystem::path document_absolute(std::filesystem::path path) {
  std::error_code ec;
  const std::filesystem::path absolute = std::filesystem::absolute(path, ec);
  return ec ? path : absolute.lexically_normal();
}

inline bool document_is_word_byte(unsigned char c) {
  return c >= 128 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
         (c >= 'A' && c <= 'Z');
}

inline std::string document_sanitize(std::string_view name) {
  std::string out;
  for (unsigned char c : name) {
    const bool keep = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                      (c >= 'A' && c <= 'Z') || c == '.' || c == '_' ||
                      c == '-';
    out.push_back(keep ? static_cast<char>(c) : '_');
    if (out.size() == 64)
      break;
  }
  return out.empty() || out.find_first_not_of("._") == std::string::npos
             ? "Untitled"
             : out;
}

// "20261219-235959" plus an optional same-second "-n". Sorting parses
// both halves, because lexical order puts the plain name after "-1" and
// "-10" before "-2".
struct SnapshotName {
  std::string stamp;
  int suffix = 0;
  std::filesystem::path path;
};

inline std::optional<SnapshotName>
document_parse_snapshot(const std::filesystem::path &path) {
  if (path.extension() != ".txt")
    return std::nullopt;
  const std::string stem = path.stem().string();
  auto digits = [](std::string_view text) {
    return !text.empty() &&
           text.find_first_not_of("0123456789") == std::string_view::npos;
  };
  if (stem.size() < 15 || stem[8] != '-' ||
      !digits(std::string_view(stem).substr(0, 8)) ||
      !digits(std::string_view(stem).substr(9, 6)))
    return std::nullopt;
  SnapshotName out{stem.substr(0, 15), 0, path};
  if (stem.size() == 15)
    return out;
  if (stem[15] != '-' || !digits(std::string_view(stem).substr(16)))
    return std::nullopt;
  const std::string_view suffix = std::string_view(stem).substr(16);
  const auto parsed = std::from_chars(suffix.data(),
                                      suffix.data() + suffix.size(), out.suffix);
  return parsed.ec == std::errc{} && out.suffix > 0
             ? std::optional(out)
             : std::nullopt;
}

inline std::vector<SnapshotName>
document_scan_snapshots(const std::filesystem::path &dir) {
  std::vector<SnapshotName> out;
  std::error_code ec;
  for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
    std::error_code entry_ec;
    if (!entry.is_regular_file(entry_ec))
      continue;
    if (auto parsed = document_parse_snapshot(entry.path()))
      out.push_back(std::move(*parsed));
  }
  std::sort(out.begin(), out.end(), [](const SnapshotName &a,
                                       const SnapshotName &b) {
    return a.stamp != b.stamp ? a.stamp > b.stamp : a.suffix > b.suffix;
  });
  return out;
}
} // namespace detail

// Newest first, duplicates moved to the front rather than repeated.
class RecentFiles {
public:
  explicit RecentFiles(std::size_t keep = 10) : keep(keep) {}

  bool add(const std::filesystem::path &path) {
    if (keep == 0 || path.empty() ||
        path.string().find_first_of("\r\n") != std::string::npos)
      return false;
    const std::filesystem::path absolute = detail::document_absolute(path);
    std::erase(entries, absolute);
    entries.insert(entries.begin(), absolute);
    if (entries.size() > keep)
      entries.resize(keep);
    return true;
  }
  [[nodiscard]] const std::vector<std::filesystem::path> &paths() const {
    return entries;
  }
  void clear() { entries.clear(); }

  // Explicit, since a file on an unmounted disk isn't gone for good.
  std::size_t prune_missing() {
    const std::size_t before = entries.size();
    std::erase_if(entries, [](const std::filesystem::path &path) {
      std::error_code ec;
      return !std::filesystem::is_regular_file(path, ec);
    });
    return before - entries.size();
  }

  bool save(const std::filesystem::path &file) const {
    std::string text;
    for (const auto &path : entries)
      text += std::format("{}\n", path.string());
    return files::write_string_atomic(file, text);
  }

  // A missing file is an empty list. Malformed lines are dropped one by
  // one; recent files aren't worth refusing a launch over.
  static RecentFiles load(const std::filesystem::path &file,
                          std::size_t keep = 10) {
    RecentFiles recent(keep);
    std::ifstream in(file, std::ios::binary);
    std::string line;
    std::vector<std::filesystem::path> loaded;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r')
        line.pop_back();
      if (line.empty())
        continue;
      const std::filesystem::path absolute =
          detail::document_absolute(line);
      if (std::find(loaded.begin(), loaded.end(), absolute) == loaded.end())
        loaded.push_back(absolute);
    }
    if (loaded.size() > keep)
      loaded.resize(keep);
    recent.entries = std::move(loaded);
    return recent;
  }

private:
  std::vector<std::filesystem::path> entries;
  std::size_t keep;
};

struct DocumentSnapshot {
  std::string label; // the filename stem, for the game to format
  std::filesystem::path path;
  std::size_t bytes = 0;
  std::size_t words = 0;
};

// The hashed suffix keeps two notes.txt in different folders apart, which
// a sanitized name alone can't do. document_id is usually the full path.
inline std::filesystem::path snapshot_dir(const std::filesystem::path &base,
                                          std::string_view document_id) {
  const std::string name = document_id.empty()
                               ? "Untitled"
                               : std::filesystem::path(document_id)
                                     .filename()
                                     .string();
  const std::uint64_t hash = core_hash(
      {reinterpret_cast<const std::uint8_t *>(document_id.data()),
       document_id.size()});
  return base /
         std::format("{}-{:08x}", detail::document_sanitize(name),
                     static_cast<std::uint32_t>(hash ^ (hash >> 32)));
}

// Timestamped in local time, never overwriting an earlier snapshot from
// the same second, then pruned to keep (0 keeps everything).
inline std::optional<std::filesystem::path>
write_snapshot(const std::filesystem::path &base,
               std::string_view document_id, std::string_view text,
               std::int64_t written_at, std::size_t keep = 20) {
  if (written_at <= 0)
    return std::nullopt;
  const auto when = to_local_time(
      std::chrono::system_clock::from_time_t(static_cast<std::time_t>(written_at)));
  if (!when)
    return std::nullopt;
  const std::string stamp =
      std::format("{:04d}{:02d}{:02d}-{:02d}{:02d}{:02d}", when->year,
                  when->month, when->day, when->hour, when->minute,
                  when->second);
  const std::filesystem::path dir = snapshot_dir(base, document_id);
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  if (ec)
    return std::nullopt;
  std::filesystem::path path;
  for (int suffix = 0;; suffix++) {
    path = dir / std::format("{}{}.txt", stamp,
                             suffix ? std::format("-{}", suffix) : "");
    if (!std::filesystem::exists(path, ec))
      break;
    ec.clear();
  }
  if (!files::write_string_atomic(path, text))
    return std::nullopt;
  if (keep > 0) {
    const auto known = detail::document_scan_snapshots(dir);
    for (std::size_t i = keep; i < known.size(); i++) {
      std::filesystem::remove(known[i].path, ec);
      ec.clear();
    }
  }
  return path;
}

// Newest first. The directory is the source of truth, so there's no index
// to disagree with what's actually there.
inline std::vector<DocumentSnapshot>
list_snapshots(const std::filesystem::path &base,
               std::string_view document_id) {
  std::vector<DocumentSnapshot> out;
  for (const auto &known :
       detail::document_scan_snapshots(snapshot_dir(base, document_id))) {
    std::ifstream in(known.path, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    DocumentSnapshot snapshot{known.path.stem().string(), known.path,
                              text.size(), 0};
    bool in_word = false;
    for (unsigned char c : text) {
      if (detail::document_is_word_byte(c)) {
        snapshot.words += in_word ? 0 : 1;
        in_word = true;
      } else {
        in_word = false;
      }
    }
    out.push_back(std::move(snapshot));
  }
  return out;
}

inline std::optional<std::string>
read_snapshot(const std::filesystem::path &path) {
  std::ifstream in(path, std::ios::binary);
  if (!in)
    return std::nullopt;
  std::string text((std::istreambuf_iterator<char>(in)),
                   std::istreambuf_iterator<char>());
  return in.bad() ? std::nullopt : std::optional(std::move(text));
}

inline bool write_recovery(const std::filesystem::path &path,
                           std::string_view content) {
  return files::write_string_atomic(path, content);
}

// Offered only when the recovery is newer than the real save. An untitled
// document has no save to beat, so any recovery counts; equal times don't,
// because a real save clears its recovery and shouldn't resurrect one.
inline std::optional<std::filesystem::path>
recovery_candidate(const std::filesystem::path &save_path,
                   const std::filesystem::path &recovery_path) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(recovery_path, ec))
    return std::nullopt;
  ec.clear();
  if (save_path.empty() || !std::filesystem::is_regular_file(save_path, ec))
    return recovery_path;
  ec.clear();
  const auto recovery_time = std::filesystem::last_write_time(recovery_path, ec);
  if (ec)
    return std::nullopt;
  const auto save_time = std::filesystem::last_write_time(save_path, ec);
  return !ec && recovery_time > save_time ? std::optional(recovery_path)
                                          : std::nullopt;
}

// Call after a real save succeeds, not before it.
inline bool clear_recovery(const std::filesystem::path &path) {
  std::error_code ec;
  std::filesystem::remove(path, ec);
  ec.clear();
  return !std::filesystem::exists(path, ec);
}

} // namespace afterhours::documents
