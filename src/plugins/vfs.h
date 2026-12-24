#pragma once

// One pack in front of the loose files, through vfs::, files::, and raylib's
// loaders. vfs:: reads stay inside the pack/roots; the process-wide callbacks
// don't, so saves outside the roots still load. Mount on the app thread.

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

// NoPack is the ordinary dev checkout; Invalid stops discovery.
enum class MountStatus { Mounted, NoPack, Invalid, Unsupported };

struct MountResult {
  MountStatus status = MountStatus::NoPack;
  MountSource source = MountSource::None;
  std::filesystem::path pack_path; // the candidate that decided the result
  bool mounted() const { return status == MountStatus::Mounted; }
};

using RaylibLoadDataCallback = unsigned char *(*)(const char *, int *);
using RaylibLoadTextCallback = char *(*)(const char *);

struct Options {
  std::filesystem::path explicit_pack; // set: the only candidate
  std::filesystem::path executable_path; // empty: the running executable
  std::vector<std::filesystem::path> loose_roots; // empty: current directory
  std::string pack_name = "assets.pak"; // empty: skip bundle and sidecar
  bool discover = true; // false: explicit_pack only
  bool install_files_callbacks = true;
  bool install_raylib_callbacks = true;
  // Raylib can't report its current loader, so callers hand theirs over.
  RaylibLoadDataCallback previous_raylib_data = nullptr;
  RaylibLoadTextCallback previous_raylib_text = nullptr;
};

namespace detail {
namespace fs = std::filesystem;

struct State {
  AssetPack pack;
  bool mounted = false;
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
  const std::vector<std::string> keys = s.pack.keys();
  const auto it = std::lower_bound(keys.begin(), keys.end(), prefix);
  return it != keys.end() && it->starts_with(prefix);
}

// Broken keeps a truncated pack from being masked by a stale loose copy.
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

inline std::optional<fs::path> find_loose(const std::string &key) {
  for (const fs::path &root : state().loose_roots) {
    const auto resolved = files::resolve_confined(root, fs::path(key));
    std::error_code ec;
    if (resolved && fs::is_regular_file(*resolved, ec))
      return resolved;
  }
  return std::nullopt;
}

inline std::optional<fs::path> resolved_dir(const fs::path &root,
                                            const std::string &key) {
  const auto resolved =
      key.empty() ? std::optional<fs::path>{canonicalish(root)}
                  : files::resolve_confined(root, fs::path(key));
  std::error_code ec;
  if (resolved && !resolved->empty() && fs::is_directory(*resolved, ec))
    return resolved;
  return std::nullopt;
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
  if (const auto loose = find_loose(key))
    return read_loose_file(*loose);
  return {};
}

inline Read read_path(const fs::path &path) {
  const auto key = key_for(path);
  if (!key)
    return {};
  return read_key(*key);
}

// Raylib frees these buffers; an empty file still gets an allocation.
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

// Overlay first; with no earlier loader, disk exactly as raylib would.
inline Read raylib_read(const char *path, bool has_previous) {
  if (!path || !*path)
    return {Lookup::Broken, {}};
  Read read = read_path(fs::path(path));
  if (read.lookup != Lookup::Miss || has_previous)
    return read;
  std::error_code ec;
  return fs::is_regular_file(fs::path(path), ec) ? read_loose_file(path)
                                                 : Read{};
}

inline unsigned char *raylib_load_data(const char *path, int *data_size) {
  if (data_size)
    *data_size = 0;
  const Read read = raylib_read(path, state().previous_raylib_data);
  if (read.lookup == Lookup::Hit)
    return malloc_bytes(read.bytes, false, data_size);
  if (read.lookup == Lookup::Miss && state().previous_raylib_data)
    return state().previous_raylib_data(path, data_size);
  return nullptr;
}

inline char *raylib_load_text(const char *path) {
  const Read read = raylib_read(path, state().previous_raylib_text);
  if (read.lookup == Lookup::Hit)
    return reinterpret_cast<char *>(malloc_bytes(read.bytes, true, nullptr));
  if (read.lookup == Lookup::Miss && state().previous_raylib_text)
    return state().previous_raylib_text(path);
  return nullptr;
}

inline void install_files_callbacks() {
  State &s = state();
  if (s.files_callbacks_installed)
    return;
  s.previous_files_data = files::load_data_callback();
  s.previous_files_text = files::load_text_callback();
  s.files_callbacks_installed = true;
  // files:: can only serve or fall through, so broken entries reach disk here.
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

inline void unmount() {
  detail::restore_raylib_callbacks();
  detail::restore_files_callbacks();
  detail::State &s = detail::state();
  s.pack.close();
  s.mounted = false;
  s.pack_path.clear();
  s.previous_raylib_data = nullptr;
  s.previous_raylib_text = nullptr;
}

inline bool install_raylib_callbacks() {
  if (!detail::state().mounted) {
    detail::restore_raylib_callbacks();
#ifdef AFTER_HOURS_USE_RAYLIB
    return true;
#endif
  }
  return detail::install_raylib_callbacks(false);
}

// Explicit, embedded, bundle, then sidecar. Missing moves on, broken stops;
// roots are adopted either way, and a failed remount leaves no pack.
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
      // Only a footer makes an executable embedded.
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
  for (const fs::path &root : detail::state().loose_roots)
    if (detail::resolved_dir(root, *key))
      return true;
  return false;
}

inline bool exists(const std::filesystem::path &path) {
  namespace fs = std::filesystem;
  if (path.empty())
    return false;
  const auto key = detail::key_for(path);
  if (key) {
    detail::State &s = detail::state();
    if (s.mounted && s.pack.contains(*key))
      return true;
    if (detail::find_loose(*key))
      return true;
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
inline std::vector<std::string> list_children(const fs::path &dir, bool dirs,
                                              const std::string &suffix) {
  const auto key = key_for(dir, true);
  if (!key)
    return {};
  const std::string prefix = key->empty() ? "" : *key + '/';
  std::set<std::string> found;
  auto accept = [&](const std::string &candidate) {
    if (!dirs && !candidate.ends_with(suffix))
      return;
    found.insert(candidate);
  };

  if (state().mounted) {
    const std::vector<std::string> keys = state().pack.keys();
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
    const auto resolved = resolved_dir(root, *key);
    std::error_code ec;
    if (!resolved)
      continue;
    for (const fs::directory_entry &entry :
         fs::directory_iterator(*resolved, ec)) {
      // Backslash names have no key that could read them back.
      const std::string name = entry.path().filename().string();
      if (name.empty() || name == "." || name == ".." ||
          name.find('\\') != std::string::npos) {
        continue;
      }
      const std::string candidate = prefix + name;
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

inline std::vector<std::string> list_files(const std::filesystem::path &dir,
                                           const std::string &extension = "") {
  return detail::list_children(dir, false, extension);
}

inline std::vector<std::string> list_subdirs(const std::filesystem::path &dir) {
  return detail::list_children(dir, true, "");
}

} // namespace afterhours::vfs
