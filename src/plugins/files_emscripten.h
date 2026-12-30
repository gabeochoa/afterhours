#pragma once

// Storage for files.h on Emscripten; files_native.h is the other half.
// Emscripten FS is memory, so commits also mirror to localStorage under the
// whole path. Invalid UTF-8 or NUL is base64.
// ~5 MB and synchronous; a refused write returns false.

#include <emscripten.h>

#include <mutex>
#include <unordered_set>

#include "../base64.h"
#include "ui/text_units.h"

namespace afterhours::files_plugin_internal {

#if defined(AFTERHOURS_WEB_SIM)
int web_local_storage_set(const char *key, const char *value);
int web_local_storage_get(const char *key, char *out, int capacity);
#else
// 1 stored, 0 refused.
inline int web_local_storage_set(const char *key, const char *value) {
  return EM_ASM_INT(
      {
        try {
          localStorage.setItem(UTF8ToString($0), UTF8ToString($1));
          return 1;
        } catch (e) {
          return 0;
        }
      },
      key, value);
}
// UTF-8 byte length, or -1 absent; no buffer sizes it exactly.
inline int web_local_storage_get(const char *key, char *out, int capacity) {
  return EM_ASM_INT(
      {
        var stored;
        try {
          stored = localStorage.getItem(UTF8ToString($0));
        } catch (e) {
          return -1;
        }
        if (stored === null)
          return -1;
        var bytes = new TextEncoder().encode(stored);
        if ($1 && $2 > 0)
          HEAPU8.set(bytes.subarray(0, Math.min(bytes.length, $2)), $1);
        return bytes.length;
      },
      key, out, capacity);
}
#endif

inline std::string web_storage_key(const fs::path &path) {
  std::error_code ec;
  return "afterhours:" + absolute_normal(path, ec).generic_string();
}

inline constexpr std::string_view WEB_STORAGE_TEXT = "afterhours/v1/text:";
inline constexpr std::string_view WEB_STORAGE_BASE64 =
    "afterhours/v1/base64:";

inline std::string web_storage_encode(std::string_view bytes) {
  const bool text =
      bytes.find('\0') == std::string_view::npos && ui::is_valid_utf8(bytes);
  return text ? std::string(WEB_STORAGE_TEXT) + std::string(bytes)
              : std::string(WEB_STORAGE_BASE64) + base64_encode(bytes);
}

inline std::optional<std::string> web_storage_decode(std::string_view stored) {
  if (stored.starts_with(WEB_STORAGE_TEXT))
    return std::string(stored.substr(WEB_STORAGE_TEXT.size()));
  if (stored.starts_with(WEB_STORAGE_BASE64))
    return base64_decode(stored.substr(WEB_STORAGE_BASE64.size()));
  return std::nullopt;
}

// Session writes localStorage never took: refused commits and file
// groups. The stale mirror must not shadow them until a commit lands.
inline std::unordered_set<std::string> &unmirrored_keys() {
  static std::unordered_set<std::string> keys;
  return keys;
}
inline std::mutex &unmirrored_mutex() {
  static std::mutex mutex;
  return mutex;
}

inline std::optional<std::string> web_storage_read(const fs::path &path) {
  if (storage_suppressed > 0)
    return std::nullopt;
  const std::string key = web_storage_key(path);
  {
    std::lock_guard<std::mutex> lock(unmirrored_mutex());
    if (unmirrored_keys().contains(key))
      return std::nullopt;
  }
  // Another tab can rewrite the key between sizing and copying.
  for (int attempt = 0; attempt < 3; attempt++) {
    const int length = web_local_storage_get(key.c_str(), nullptr, 0);
    if (length < 0)
      return std::nullopt;
    std::string stored(static_cast<std::size_t>(length), '\0');
    const int copied =
        web_local_storage_get(key.c_str(), stored.data(), length);
    if (copied < 0)
      return std::nullopt;
    if (copied > length)
      continue;
    stored.resize(static_cast<std::size_t>(copied));
    std::optional<std::string> decoded = web_storage_decode(stored);
    if (!decoded)
      log_warn("read_bytes: the localStorage value for {} isn't one this "
               "library wrote, so it wasn't trusted",
               path.string());
    return decoded;
  }
  log_warn("read_bytes: {} kept changing in localStorage while it was "
           "being read",
           path.string());
  return std::nullopt;
}

inline bool storage_commit(const fs::path &path, std::string_view content) {
  const std::string key = web_storage_key(path);
  if (storage_suppressed > 0) {
    std::lock_guard<std::mutex> lock(unmirrored_mutex());
    unmirrored_keys().insert(key);
    return true;
  }
  const std::string value = web_storage_encode(content);
  if (web_local_storage_set(key.c_str(), value.c_str()) == 1) {
    std::lock_guard<std::mutex> lock(unmirrored_mutex());
    unmirrored_keys().erase(key);
    return true;
  }
  {
    std::lock_guard<std::mutex> lock(unmirrored_mutex());
    unmirrored_keys().insert(key);
  }
  log_warn("write_string_atomic: localStorage refused {} ({} bytes). The "
           "file exists for this session only, so the save didn't count",
           path.string(), content.size());
  return false;
}

inline std::optional<std::string> storage_read(const fs::path &path) {
  // Mirror first: preloads were never written through it and fall through.
  if (auto stored = web_storage_read(path))
    return stored;
  return read_filesystem(path);
}

inline bool storage_exists(const fs::path &path) {
  return web_storage_read(path).has_value() || filesystem_exists(path);
}

// fsync of a memory directory proves nothing.
inline std::string storage_sync_dir(const fs::path &) { return {}; }

} // namespace afterhours::files_plugin_internal
