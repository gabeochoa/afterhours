#pragma once

// Storage for files.h on native platforms; files_emscripten.h is the other
// half. The filesystem is the storage, so a written file needs no commit.

namespace afterhours::files_plugin_internal {

inline bool storage_commit(const fs::path &, std::string_view) { return true; }

inline std::optional<std::string> storage_read(const fs::path &path) {
  return read_filesystem(path);
}

inline bool storage_exists(const fs::path &path) {
  return filesystem_exists(path);
}

inline std::string storage_sync_dir(const fs::path &dir) {
  return sync_dir(dir);
}

} // namespace afterhours::files_plugin_internal
