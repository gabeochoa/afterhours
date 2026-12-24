#pragma once

// One pack in front of the loose files, so a shipped build can carry its
// resources in a single assets.pak (or appended to the executable) while a
// dev checkout keeps reading the tree it already has.
//
// Paths here are the paths the game already uses, relative to a loose root.
// A game that loads "resources/levels/a.json" from its install directory
// packs that directory with tools/pack_assets.py, mounts the result, and no
// load site changes: the pack answers first, the loose roots answer for
// anything the pack doesn't carry, and a checkout with no pack at all is
// served entirely loose. Mounting also installs the files:: callbacks and,
// on raylib, raylib's own file-data and file-text loaders, because most
// assets never pass through this namespace at all. Textures, fonts, and
// sounds go straight to raylib.
//
// The vfs:: reads are confined to the pack and the loose roots. Traversal
// above a root and absolute paths outside every root are refused, and
// loose symlinks that escape their root aren't followed. The installed
// callbacks are deliberately wider, because they replace loaders the whole
// process shares: a save file or a user's own document outside the roots
// still loads from disk exactly as it would have without a pack. Mounting a
// pack isn't a sandbox, and pretending otherwise would break those loads.
//
// There's one mounted pack per process, which matches raylib's process-wide
// callbacks. Mount and unmount on the app thread before concurrent loads
// start; reads themselves open their own streams, so a job pool can decode
// through the callbacks in parallel.

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../warn_once.h"
#include "asset_pack.h"
#include "files.h"

#ifdef AFTER_HOURS_USE_RAYLIB
#include "../graphics_common.h"
#endif

namespace afterhours::vfs {

enum class MountSource { None, Explicit, Embedded, Bundle, Sidecar };

// NoPack is the ordinary dev-checkout answer, not an error. Invalid means
// a pack somebody shipped on purpose couldn't be read, and discovery stops
// there rather than quietly serving different assets from the next
// candidate.
enum class MountStatus { Mounted, NoPack, Invalid, Unsupported };

struct MountResult {
  MountStatus status = MountStatus::NoPack;
  MountSource source = MountSource::None;
  std::filesystem::path pack_path; // the candidate that decided the result
  bool mounted() const { return status == MountStatus::Mounted; }
  explicit operator bool() const { return mounted(); }
};

// Raylib's loader signatures, spelled out here so Options has the same
// shape on every backend.
using RaylibLoadDataCallback = unsigned char *(*)(const char *, int *);
using RaylibLoadTextCallback = char *(*)(const char *);

struct Options {
  // An explicit pack, from a --pack flag say. When it's set, nothing else
  // is tried: a caller who named a pack shouldn't get a different one.
  std::filesystem::path explicit_pack;
  // Where discovery looks for an embedded overlay, a macOS bundle pack,
  // and a sidecar. Empty means files::get_executable_path(). Tests and
  // tools inject a copy here; nothing about discovery needs the real
  // running binary.
  std::filesystem::path executable_path;
  // Roots for loose fallback and for mapping absolute paths back to keys,
  // searched in order. Empty means the current directory. A bundled game
  // usually passes the parent of its resource folder, so the absolute
  // paths files::get_resource_path returns land on the same keys the
  // relative loads use.
  std::vector<std::filesystem::path> loose_roots;
  // The bundle and sidecar filename. Empty skips both candidates.
  std::string pack_name = "assets.pak";
  // False tries only explicit_pack and leaves the loose roots configured,
  // which is what a tool that must never pick up a stray sidecar wants.
  bool discover = true;
  bool install_files_callbacks = true;
  bool install_raylib_callbacks = true;
  // Raylib offers no way to ask what loader is currently installed, so a
  // caller that set one hands it over here. The overlay chains to it for
  // paths it doesn't serve and puts it back on unmount. Leave these null
  // and unmount simply clears raylib's callbacks, which restores raylib's
  // own disk loaders.
  RaylibLoadDataCallback previous_raylib_data = nullptr;
  RaylibLoadTextCallback previous_raylib_text = nullptr;
};

namespace detail {
namespace fs = std::filesystem;

struct State {
  AssetPack pack;
  bool mounted = false;
  MountSource source = MountSource::None;
  fs::path pack_path;
  std::vector<fs::path> loose_roots{"."};
  files::LoadDataCallback previous_files_data;
  files::LoadTextCallback previous_files_text;
  bool files_callbacks_installed = false;
  bool raylib_callbacks_installed = false;
  RaylibLoadDataCallback previous_raylib_data = nullptr;
  RaylibLoadTextCallback previous_raylib_text = nullptr;
};

inline State &state() {
  static State s;
  return s;
}

inline fs::path canonicalish(const fs::path &path) {
  std::error_code ec;
  fs::path absolute = fs::absolute(path, ec);
  if (ec)
    return {};
  fs::path out = fs::weakly_canonical(absolute, ec);
  return ec ? fs::path{} : out;
}

// The key a path names, or nothing when the path isn't inside the overlay.
// Relative paths normalize directly. Absolute paths have to sit under a
// loose root, which is what lets a canonicalized bundle path and a plain
// "resources/a.json" reach the same pack entry without hardcoding any
// directory name.
inline std::optional<std::string> key_for(const fs::path &path,
                                          bool allow_root = false) {
  if (path.empty())
    return allow_root ? std::optional<std::string>{""} : std::nullopt;
  if (!path.is_absolute())
    return AssetPack::normalize_key(path.string(), allow_root);
  const fs::path input = canonicalish(path);
  if (input.empty())
    return std::nullopt;
  for (const fs::path &root : state().loose_roots) {
    const fs::path base = canonicalish(root);
    if (base.empty() || !files::path_within_root(base, input))
      continue;
    const fs::path relative = input.lexically_relative(base);
    if (relative.empty() || relative == ".")
      return allow_root ? std::optional<std::string>{""} : std::nullopt;
    return AssetPack::normalize_key(relative.string(), allow_root);
  }
  return std::nullopt;
}

inline bool pack_dir_exists(const std::string &key) {
  const State &s = state();
  if (!s.mounted)
    return false;
  if (key.empty())
    return true;
  const std::string prefix = key + '/';
  const std::vector<std::string> &keys = s.pack.sorted_keys();
  const auto it = std::lower_bound(keys.begin(), keys.end(), prefix);
  return it != keys.end() && it->starts_with(prefix);
}

// Hit, an honest miss, or a file that should have been readable and wasn't.
// The third case keeps a pack truncated after mounting from being masked
// by a stale loose copy of the same asset.
enum class Lookup { Hit, Miss, Broken };
struct Read {
  Lookup lookup = Lookup::Miss;
  std::vector<std::uint8_t> bytes;
};

inline Read read_loose_file(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  if (!in)
    return {Lookup::Broken, {}};
  std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
  if (in.bad())
    return {Lookup::Broken, {}};
  return {Lookup::Hit, std::move(bytes)};
}

inline Read read_key(const std::string &key) {
  State &s = state();
  if (s.mounted && s.pack.contains(key)) {
    if (auto bytes = s.pack.read(key))
      return {Lookup::Hit, std::move(*bytes)};
    log_warn("vfs: {} is in {} but couldn't be read, so the loose copy "
             "isn't being substituted",
             key, s.pack_path.string());
    return {Lookup::Broken, {}};
  }
  for (const fs::path &root : s.loose_roots) {
    const auto resolved = files::resolve_confined(root, fs::path(key));
    std::error_code ec;
    if (resolved && fs::is_regular_file(*resolved, ec))
      return read_loose_file(*resolved);
  }
  return {};
}

inline Read read_path(const fs::path &path) {
  const auto key = key_for(path);
  if (!key)
    return {};
  return read_key(*key);
}

// Raylib hands its callers malloc'd memory that UnloadFileData and
// UnloadFileText free, so that's what the callbacks return. An empty file
// still gets a real allocation: null means missing, and a zero-byte asset
// exists.
inline unsigned char *malloc_bytes(const std::vector<std::uint8_t> &bytes,
                                   bool nul_terminate, int *data_size) {
  if (data_size)
    *data_size = 0;
  if (bytes.size() > static_cast<size_t>(INT_MAX))
    return nullptr;
  const size_t alloc = bytes.size() + (nul_terminate ? 1 : 0);
  auto *buf = static_cast<unsigned char *>(std::malloc(alloc ? alloc : 1));
  if (!buf)
    return nullptr;
  if (!bytes.empty())
    std::memcpy(buf, bytes.data(), bytes.size());
  if (nul_terminate)
    buf[bytes.size()] = '\0';
  if (data_size)
    *data_size = static_cast<int>(bytes.size());
  return buf;
}

inline std::optional<std::vector<std::uint8_t>>
read_original_disk(const char *path) {
  std::error_code ec;
  if (!fs::is_regular_file(fs::path(path), ec))
    return std::nullopt;
  Read read = read_loose_file(fs::path(path));
  if (read.lookup != Lookup::Hit)
    return std::nullopt;
  return std::move(read.bytes);
}

// Pack first, then loose roots, then whatever loader the caller had
// before. That loader's answer is final, refusals included, because it was
// final before the pack mounted. With no earlier loader, the path opens
// exactly as raylib would have opened it, which is what keeps saves and
// user files outside the roots loading normally.
inline unsigned char *raylib_load_data(const char *path, int *data_size) {
  if (data_size)
    *data_size = 0;
  if (!path || !*path)
    return nullptr;
  const Read read = read_path(fs::path(path));
  if (read.lookup == Lookup::Hit)
    return malloc_bytes(read.bytes, false, data_size);
  if (read.lookup == Lookup::Broken)
    return nullptr;
  if (state().previous_raylib_data)
    return state().previous_raylib_data(path, data_size);
  if (const auto bytes = read_original_disk(path))
    return malloc_bytes(*bytes, false, data_size);
  return nullptr;
}

inline char *raylib_load_text(const char *path) {
  if (!path || !*path)
    return nullptr;
  const Read read = read_path(fs::path(path));
  if (read.lookup == Lookup::Hit)
    return reinterpret_cast<char *>(malloc_bytes(read.bytes, true, nullptr));
  if (read.lookup == Lookup::Broken)
    return nullptr;
  if (state().previous_raylib_text)
    return state().previous_raylib_text(path);
  if (const auto bytes = read_original_disk(path))
    return reinterpret_cast<char *>(malloc_bytes(*bytes, true, nullptr));
  return nullptr;
}

inline void install_files_callbacks() {
  State &s = state();
  if (s.files_callbacks_installed)
    return;
  s.previous_files_data = files::load_data_callback();
  s.previous_files_text = files::load_text_callback();
  s.files_callbacks_installed = true;
  // The files:: seam has no way to refuse a path, only to serve it or fall
  // through, so a broken pack entry reaches the disk here even though
  // vfs::read_bytes won't substitute the loose copy.
  files::set_load_file_data_callback(
      [](const fs::path &path) -> std::optional<std::vector<std::uint8_t>> {
        const Read read = read_path(path);
        if (read.lookup == Lookup::Hit)
          return read.bytes;
        if (state().previous_files_data)
          return state().previous_files_data(path);
        return std::nullopt;
      });
  files::set_load_file_text_callback(
      [](const fs::path &path) -> std::optional<std::string> {
        const Read read = read_path(path);
        if (read.lookup == Lookup::Hit)
          return std::string(read.bytes.begin(), read.bytes.end());
        if (state().previous_files_text)
          return state().previous_files_text(path);
        return std::nullopt;
      });
}

inline void restore_files_callbacks() {
  State &s = state();
  if (!s.files_callbacks_installed)
    return;
  s.files_callbacks_installed = false;
  files::set_load_file_data_callback(std::move(s.previous_files_data));
  files::set_load_file_text_callback(std::move(s.previous_files_text));
  s.previous_files_data = nullptr;
  s.previous_files_text = nullptr;
}

inline bool install_raylib_callbacks(bool quiet) {
#ifdef AFTER_HOURS_USE_RAYLIB
  (void)quiet;
  raylib::SetLoadFileDataCallback(raylib_load_data);
  raylib::SetLoadFileTextCallback(raylib_load_text);
  state().raylib_callbacks_installed = true;
  return true;
#else
  if (!quiet)
    warn_once(0, "@notimplemented vfs::install_raylib_callbacks on this "
                 "backend (no raylib); the vfs:: reads and files:: "
                 "callbacks still serve the pack");
  return false;
#endif
}

inline void restore_raylib_callbacks() {
  State &s = state();
  if (!s.raylib_callbacks_installed)
    return;
  s.raylib_callbacks_installed = false;
#ifdef AFTER_HOURS_USE_RAYLIB
  raylib::SetLoadFileDataCallback(s.previous_raylib_data);
  raylib::SetLoadFileTextCallback(s.previous_raylib_text);
#endif
}
} // namespace detail

inline bool is_mounted() { return detail::state().mounted; }
inline MountSource source() { return detail::state().source; }
inline std::filesystem::path mounted_path() { return detail::state().pack_path; }
inline size_t entry_count() {
  return detail::state().mounted ? detail::state().pack.size() : 0;
}
inline std::vector<std::filesystem::path> loose_roots() {
  return detail::state().loose_roots;
}

// Unmount the pack and put every callback back the way it was found. The
// loose roots stay configured, so reads in a dev checkout keep working
// after a pack goes away.
inline void unmount() {
  detail::restore_raylib_callbacks();
  detail::restore_files_callbacks();
  detail::State &s = detail::state();
  s.pack.close();
  s.mounted = false;
  s.source = MountSource::None;
  s.pack_path.clear();
  s.previous_raylib_data = nullptr;
  s.previous_raylib_text = nullptr;
}

// Put the pack's raylib loaders back after something else cleared them.
// Returns false, and says why once, on backends without raylib; with no
// pack mounted it clears raylib's callbacks the way unmount would.
inline bool install_raylib_callbacks() {
  if (!detail::state().mounted) {
    detail::restore_raylib_callbacks();
#ifdef AFTER_HOURS_USE_RAYLIB
    return true;
#else
    return detail::install_raylib_callbacks(false);
#endif
  }
  return detail::install_raylib_callbacks(false);
}

// Mount a pack and install the callbacks. Discovery order is the explicit
// pack, an overlay embedded in the executable, a macOS bundle's
// Contents/Resources/<pack_name>, then a sidecar beside the executable. A
// candidate that's missing moves the search along, while one that exists
// and can't be read stops it. Remounting unmounts first, so a failed
// remount leaves no pack and restored callbacks rather than half a state.
//
// The loose roots from Options are adopted whatever the outcome is, because
// a checkout with no pack still wants its reads pointed at the right tree.
// While a pack is mounted the overlay owns the callbacks it installed, so
// install your own before mounting and let it chain to them.
inline MountResult mount(const Options &options = {}) {
  namespace fs = std::filesystem;
  unmount();
  detail::State &s = detail::state();
  s.loose_roots = options.loose_roots.empty()
                      ? std::vector<fs::path>{"."}
                      : options.loose_roots;
  s.previous_raylib_data = options.previous_raylib_data;
  s.previous_raylib_text = options.previous_raylib_text;

  auto finish = [&](AssetPack pack, MountSource from, const fs::path &path) {
    s.pack = std::move(pack);
    s.mounted = true;
    s.source = from;
    s.pack_path = path;
    if (options.install_files_callbacks)
      detail::install_files_callbacks();
    if (options.install_raylib_callbacks)
      detail::install_raylib_callbacks(true);
    log_info("vfs: mounted {} ({} files)", path.string(), s.pack.size());
    return MountResult{MountStatus::Mounted, from, path};
  };
  auto refuse = [&](AssetPack::OpenStatus status, MountSource from,
                    const fs::path &path) {
    const bool unsupported = status == AssetPack::OpenStatus::Unsupported;
    log_warn("vfs: {} {}, so no pack is mounted", path.string(),
             unsupported ? "is a newer pack version than this library reads"
                         : "isn't a readable APAK pack");
    return MountResult{unsupported ? MountStatus::Unsupported
                                   : MountStatus::Invalid,
                       from, path};
  };

  if (!options.explicit_pack.empty()) {
    AssetPack pack;
    const auto status = pack.try_open(options.explicit_pack.string());
    if (status == AssetPack::OpenStatus::Ok)
      return finish(std::move(pack), MountSource::Explicit,
                    options.explicit_pack);
    if (status == AssetPack::OpenStatus::Missing) {
      log_warn("vfs: explicit pack {} doesn't exist, so no pack is mounted",
               options.explicit_pack.string());
      return {MountStatus::NoPack, MountSource::Explicit,
              options.explicit_pack};
    }
    return refuse(status, MountSource::Explicit, options.explicit_pack);
  }
  if (!options.discover)
    return {};

  const fs::path exe = options.executable_path.empty()
                           ? files::get_executable_path()
                           : options.executable_path;
  if (exe.empty())
    return {};

  {
    std::error_code ec;
    if (fs::is_regular_file(exe, ec)) {
      AssetPack pack;
      const auto status = pack.try_open(exe.string());
      // Only a footer makes an executable embedded. A plain pack at offset
      // zero is a file somebody renamed, and the bundle or sidecar beside
      // it is the more likely intent.
      if (status == AssetPack::OpenStatus::Ok && pack.has_footer())
        return finish(std::move(pack), MountSource::Embedded, exe);
      if (status == AssetPack::OpenStatus::Invalid ||
          status == AssetPack::OpenStatus::Unsupported) {
        return refuse(status, MountSource::Embedded, exe);
      }
    }
  }

  std::vector<std::pair<MountSource, fs::path>> candidates;
  const fs::path exe_dir = exe.parent_path();
  if (!options.pack_name.empty()) {
    // A .app only, recognised by the Contents/MacOS layout the way
    // files.cpp recognises it, rather than by a directory that happens to
    // be called MacOS.
    if (exe_dir.filename() == "MacOS" &&
        exe_dir.parent_path().filename() == "Contents") {
      candidates.emplace_back(MountSource::Bundle, exe_dir.parent_path() /
                                                       "Resources" /
                                                       options.pack_name);
    }
    candidates.emplace_back(MountSource::Sidecar, exe_dir / options.pack_name);
  }
  for (const auto &[from, path] : candidates) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec))
      continue;
    AssetPack pack;
    const auto status = pack.try_open(path.string());
    if (status == AssetPack::OpenStatus::Ok)
      return finish(std::move(pack), from, path);
    return refuse(status, from, path);
  }
  return {};
}

inline bool dir_exists(const std::filesystem::path &dir) {
  namespace fs = std::filesystem;
  const auto key = detail::key_for(dir, true);
  if (!key)
    return false;
  if (detail::pack_dir_exists(*key))
    return true;
  for (const fs::path &root : detail::state().loose_roots) {
    std::error_code ec;
    const auto resolved =
        key->empty() ? std::optional<fs::path>{detail::canonicalish(root)}
                     : files::resolve_confined(root, fs::path(*key));
    if (resolved && !resolved->empty() && fs::is_directory(*resolved, ec))
      return true;
  }
  return false;
}

// A file or a directory, in the pack or under a loose root. Pack
// directories count even though APAK only stores files, since a caller
// asking whether "resources/levels" exists shouldn't have to know which
// side answered.
inline bool exists(const std::filesystem::path &path) {
  namespace fs = std::filesystem;
  if (path.empty())
    return false;
  const auto key = detail::key_for(path);
  if (key) {
    detail::State &s = detail::state();
    if (s.mounted && s.pack.contains(*key))
      return true;
    for (const fs::path &root : s.loose_roots) {
      std::error_code ec;
      const auto resolved = files::resolve_confined(root, fs::path(*key));
      if (resolved && fs::is_regular_file(*resolved, ec))
        return true;
    }
  }
  return dir_exists(path);
}

inline std::optional<std::vector<std::uint8_t>>
read_bytes(const std::filesystem::path &path) {
  detail::Read read = detail::read_path(path);
  if (read.lookup != detail::Lookup::Hit)
    return std::nullopt;
  return std::move(read.bytes);
}

inline std::optional<std::string> read_text(const std::filesystem::path &path) {
  const auto bytes = read_bytes(path);
  if (!bytes)
    return std::nullopt;
  return std::string(bytes->begin(), bytes->end());
}

namespace detail {
// Immediate children of a directory, merged across the pack and every
// loose root. Results are full keys ("resources/levels/a.json"), sorted,
// and each name appears once however many places carry it.
inline std::vector<std::string> list_children(const fs::path &dir, bool dirs,
                                              const std::string &suffix) {
  const auto key = key_for(dir, true);
  if (!key)
    return {};
  const std::string prefix = key->empty() ? "" : *key + '/';
  std::set<std::string> found;
  auto accept = [&](const std::string &candidate) {
    if (!dirs && !suffix.empty() &&
        (candidate.size() < suffix.size() ||
         candidate.compare(candidate.size() - suffix.size(), suffix.size(),
                           suffix) != 0)) {
      return;
    }
    found.insert(candidate);
  };

  if (state().mounted) {
    const std::vector<std::string> &keys = state().pack.sorted_keys();
    for (auto it = std::lower_bound(keys.begin(), keys.end(), prefix);
         it != keys.end() && it->starts_with(prefix); ++it) {
      const size_t slash = it->find('/', prefix.size());
      if (dirs) {
        if (slash != std::string::npos)
          accept(it->substr(0, slash));
      } else if (slash == std::string::npos) {
        accept(*it);
      }
    }
  }
  for (const fs::path &root : state().loose_roots) {
    const auto resolved =
        key->empty() ? std::optional<fs::path>{canonicalish(root)}
                     : files::resolve_confined(root, fs::path(*key));
    std::error_code ec;
    if (!resolved || resolved->empty() || !fs::is_directory(*resolved, ec))
      continue;
    for (const fs::directory_entry &entry :
         fs::directory_iterator(*resolved, ec)) {
      const std::string name = entry.path().filename().string();
      // A backslash is a separator in a key, so a loose file that carries
      // one in its POSIX name has no key that could read it back. Skipping
      // it beats listing a path that opens something else.
      if (name.empty() || name == "." || name == ".." ||
          name.find('\\') != std::string::npos) {
        continue;
      }
      const std::string candidate = prefix + name;
      // Confined resolution per child, not just per directory: a symlinked
      // child pointing outside the root isn't part of the overlay.
      const auto child = files::resolve_confined(root, fs::path(candidate));
      ec.clear();
      if (!child)
        continue;
      if (dirs ? fs::is_directory(*child, ec)
               : fs::is_regular_file(*child, ec)) {
        accept(candidate);
      }
    }
  }
  return {found.begin(), found.end()};
}
} // namespace detail

// Immediate files, optionally filtered by suffix (".json"). Empty
// directories aren't in APAK at all, so a directory only the loose side
// has still lists loose children and nothing else.
inline std::vector<std::string> list_files(const std::filesystem::path &dir,
                                           const std::string &extension = "") {
  return detail::list_children(dir, false, extension);
}

inline std::vector<std::string> list_subdirs(const std::filesystem::path &dir) {
  return detail::list_children(dir, true, "");
}

} // namespace afterhours::vfs
