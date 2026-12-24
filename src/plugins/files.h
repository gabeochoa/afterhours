#pragma once

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <sstream>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "../core/base_component.h"
#include "../ecs.h"
#include "../core/system.h"
#include "../developer.h"
#include "../file_drop.h"
#include "../logging.h"

#include <fcntl.h>

#ifdef _WIN32
#include <io.h>
#include <sys/locking.h>
#include <process.h>
#include <sys/stat.h>
extern "C" __declspec(dllimport) int __stdcall MoveFileExW(const wchar_t *,
                                                           const wchar_t *,
                                                           unsigned long);
extern "C" __declspec(dllimport) unsigned long __stdcall GetLastError();
#else
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// Compile-time check: ensure files.cpp is compiled in your project
// If you see a linker error about ProvidesResourcePaths constructor,
// make sure to compile vendor/afterhours/src/plugins/files.cpp
#ifndef AFTERHOURS_FILES_CPP_COMPILED
// This will cause a linker error if files.cpp is not compiled
// The error message will guide you to compile the .cpp file
namespace afterhours {
namespace files_plugin_internal {
void _require_files_cpp_compiled();
} // namespace files_plugin_internal
} // namespace afterhours
#endif

namespace afterhours {
namespace fs = std::filesystem;

namespace files_plugin_internal {
#ifdef _WIN32
constexpr unsigned long MOVE_REPLACE_EXISTING = 0x1;
constexpr unsigned long MOVE_WRITE_THROUGH = 0x8;
inline long process_id() { return static_cast<long>(::_getpid()); }
inline int open_new(const fs::path &p) {
  return ::_wopen(p.c_str(),
                  _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY | _O_NOINHERIT,
                  _S_IREAD | _S_IWRITE);
}
inline long write_some(int fd, const char *data, size_t n) {
  return ::_write(fd, data,
                  static_cast<unsigned>(std::min<size_t>(n, 1u << 30)));
}
inline bool sync_fd(int fd) { return ::_commit(fd) == 0; }
inline bool close_fd(int fd) { return ::_close(fd) == 0; }
inline std::string replace_file(const fs::path &from, const fs::path &to) {
  if (MoveFileExW(from.c_str(), to.c_str(),
                  MOVE_REPLACE_EXISTING | MOVE_WRITE_THROUGH))
    return {};
  return "Win32 error " + std::to_string(GetLastError());
}
inline std::string sync_dir(const fs::path &) { return {}; }
inline std::string copy_mode(const fs::path &, int) { return {}; }
// There's no flock here, and this header doesn't include <windows.h> to go
// looking for LockFileEx. The CRT's _locking is the same idea over a byte
// range: exclusive, tied to the open handle, and dropped by the operating
// system when the process dies or the handle closes. Two differences are
// worth knowing. Windows byte locks are mandatory where flock is advisory,
// so another process can't even read the locked byte, and _LK_LOCK gives up
// after about ten seconds, which is why the waiting spelling below retries
// _LK_NBLCK itself rather than trusting it.
inline int open_lock_file(const fs::path &p) {
  return ::_wopen(p.c_str(), _O_RDWR | _O_CREAT | _O_BINARY | _O_NOINHERIT,
                  _S_IREAD | _S_IWRITE);
}
inline int try_lock_fd(int fd) {
  // _locking works from the current position, so say where that is.
  ::_lseek(fd, 0, SEEK_SET);
  return ::_locking(fd, _LK_NBLCK, 1);
}
inline void unlock_fd(int fd) {
  ::_lseek(fd, 0, SEEK_SET);
  ::_locking(fd, _LK_UNLCK, 1);
}
inline bool lock_was_contended(int err) { return err == EACCES || err == EDEADLOCK; }
#else
inline long process_id() { return static_cast<long>(::getpid()); }
inline int open_new(const fs::path &p) {
  return ::open(p.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
}
inline long write_some(int fd, const char *data, size_t n) {
  return static_cast<long>(::write(fd, data, n));
}
inline bool sync_fd(int fd) {
#ifdef F_FULLFSYNC
  if (::fcntl(fd, F_FULLFSYNC) == 0)
    return true;
#endif
  return ::fsync(fd) == 0;
}
inline bool close_fd(int fd) { return ::close(fd) == 0; }
inline std::string replace_file(const fs::path &from, const fs::path &to) {
  if (::rename(from.c_str(), to.c_str()) == 0)
    return {};
  return std::strerror(errno);
}
inline std::string sync_dir(const fs::path &dir) {
  const int fd = ::open(dir.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    return std::strerror(errno);
  std::string err = sync_fd(fd) ? "" : std::strerror(errno);
  ::close(fd);
  return err;
}
inline std::string copy_mode(const fs::path &from, int fd) {
  struct stat existing {};
  if (::stat(from.c_str(), &existing) != 0)
    return {};
  if (::fchmod(fd, existing.st_mode & 07777) != 0)
    return std::strerror(errno);
  return {};
}
inline int open_lock_file(const fs::path &p) {
  return ::open(p.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0666);
}
#ifdef __EMSCRIPTEN__
// try_lock_slot answers Unsupported before it gets here. These exist so
// SlotLock::unlock still compiles.
inline int try_lock_fd(int) { return -1; }
inline void unlock_fd(int) {}
#else
inline int try_lock_fd(int fd) { return ::flock(fd, LOCK_EX | LOCK_NB); }
inline void unlock_fd(int fd) { ::flock(fd, LOCK_UN); }
#endif
inline bool lock_was_contended(int err) {
  return err == EWOULDBLOCK || err == EACCES;
}
#endif
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
inline bool process_alive(long) { return false; }
#else
inline bool process_alive(long pid) {
  return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno != ESRCH;
}
#endif
}

struct files : developer::Plugin {
  struct ProvidesResourcePaths : BaseComponent {
    std::string game_name;
    std::string root_folder = "resources";
    fs::path resource_folder_path;
    fs::path save_folder_path;
    fs::path config_folder_path;
    fs::path cache_folder_path;

    ProvidesResourcePaths() = default;
    // Constructor implementation in files.cpp to avoid including
    // platform_folders.h in header
    ProvidesResourcePaths(const std::string &game_name,
                          const std::string &root_folder);

    // Inline getters (trivial)
    [[nodiscard]] fs::path get_resource_path(const std::string &group,
                                             const std::string &name) const {
      return resource_folder_path / fs::path(group) / fs::path(name);
    }

    [[nodiscard]] fs::path get_save_path() const { return save_folder_path; }

    [[nodiscard]] fs::path get_config_path() const {
      return config_folder_path;
    }

    [[nodiscard]] fs::path get_cache_path() const { return cache_folder_path; }

    // Implementation in files.cpp
    void for_resources_in_group(
        const std::string &group,
        const std::function<void(std::string, std::string, std::string)> &cb)
        const;

    void for_resources_in_folder(
        const std::string &group, const std::string &folder,
        const std::function<void(std::string, std::string)> &cb) const;

    bool ensure_directory_exists(const fs::path &path);
  };

  struct TestRoots {
    fs::path root;
    fs::path save;
    fs::path config;
    fs::path temp;

    TestRoots();
    ~TestRoots();
    TestRoots(const TestRoots &) = delete;
    TestRoots &operator=(const TestRoots &) = delete;

  private:
    TestRoots *previous = nullptr;
    std::optional<std::pair<fs::path, fs::path>> provider_paths;
  };
  inline static TestRoots *active_test_roots = nullptr;

  static bool maybe_install_e2e_test_roots(int argc, char *argv[]);

  // Non-templated version for PluginCore concept compatibility
  // Note: For actual files functionality, use the overload with game_name.
  static void add_singleton_components(Entity &entity) {
    // Default initialization with empty game name
    add_singleton_components(entity, "", "resources");
  }

  // Implementation in files.cpp
  static void
  add_singleton_components(Entity &entity, const std::string &game_name,
                           const std::string &root_folder = "resources");

  static void enforce_singletons(SystemManager &sm);

  static void register_update_systems(SystemManager &) {}

  // API methods - implementation in files.cpp
  static ProvidesResourcePaths *get_provider();

  static void init(const std::string &game_name,
                   const std::string &root_folder = "resources");

  static fs::path get_resource_path(const std::string &group,
                                    const std::string &name);

  static fs::path get_save_path();

  static fs::path get_config_path();

  static fs::path get_cache_path();

  // Directory containing the running executable, or empty if unknown.
  // Available before init(); empty on Emscripten.
  static fs::path get_executable_dir();

  // The user's Documents folder (~/Documents etc.), or empty on Emscripten.
  // Available before init(); the caller adds its own subfolder.
  static fs::path get_documents_path();

  // Show path in the platform file manager (Finder/Explorer/open folder).
  // False when the path does not exist or the platform is unsupported
  // (Emscripten). Testable seam: reveal_command() builds the invocation
  // without running it, so tests never pop a window.
  static std::optional<std::vector<std::string>>
  reveal_command(const fs::path &path);
  static bool reveal(const fs::path &path);

  static void for_resources_in_group(
      const std::string &group,
      const std::function<void(std::string, std::string, std::string)> &cb);

  static void for_resources_in_folder(
      const std::string &group, const std::string &folder,
      const std::function<void(std::string, std::string)> &cb);

  static bool ensure_directory_exists(const fs::path &path);

  // If a <root_folder>/ dir sits next to the executable (packaged layout),
  // chdir there so cwd-relative "<root_folder>/..." loads resolve. Skipped when
  // cwd already has that folder (dev: run from the repo root). No-op on
  // Emscripten (preload mounts at /<root_folder>).
  static void
  chdir_to_resource_root(const std::string &root_folder = "resources");

  // Suffix for in-progress writes. Distinctive so the sweep never deletes a
  // caller's own .tmp file.
  static constexpr const char *TEMP_SUFFIX = ".afh-tmp";

  // Defined here rather than in files.cpp: these are plain std::filesystem
  // helpers with no singleton or platform_folders dependency, and theme_io
  // (pulled in by ui.h) needs them without forcing every UI consumer to link
  // files.cpp.

  static bool path_within_root(const fs::path &base, const fs::path &p) {
    auto b = base.begin();
    auto it = p.begin();
    for (; b != base.end(); ++b, ++it)
      if (it == p.end() || *it != *b)
        return false;
    return true;
  }

  static std::optional<fs::path> resolve_confined(const fs::path &root,
                                                  const fs::path &relative) {
    if (relative.is_absolute() || relative.has_root_name())
      return std::nullopt;
    std::error_code ec;
    const fs::path base = fs::weakly_canonical(fs::absolute(root, ec), ec);
    if (ec)
      return std::nullopt;
    fs::path cur = base;
    for (const auto &part : relative) {
      const std::string name = part.string();
      if (name.empty() || name == ".")
        continue;
      if (name == "..") {
        if (cur == base)
          return std::nullopt;
        cur = cur.parent_path();
        continue;
      }
      cur /= part;
      ec.clear();
      if (fs::is_symlink(cur, ec)) {
        const fs::path target = fs::canonical(cur, ec);
        if (ec || !path_within_root(base, target))
          return std::nullopt;
        cur = target;
      }
    }
    return cur;
  }

  // ── Atomic writes you can interrogate, and the lock around a slot ──
  //
  // Rockbottom owned POSIX flock in two languages, knew the temp suffix by
  // name so it could wipe a slot, and got one bool back from a writer that
  // counted a failed directory fsync as success. The writer below fixes
  // that last part for everybody, including the bool spelling. The lock and
  // remove_temp_files_for (beside sweep_temp_files, at the end of this
  // struct) are what a save system shouldn't have to know.

  enum class AtomicWriteStep {
    None,
    CreateTemp,
    CopyMode,
    Write,
    SyncFile,
    Close,
    Rename,
    SyncDirectory,
  };

  static const char *atomic_write_step_name(AtomicWriteStep step) {
    switch (step) {
    case AtomicWriteStep::None:
      return "none";
    case AtomicWriteStep::CreateTemp:
      return "create temp";
    case AtomicWriteStep::CopyMode:
      return "chmod";
    case AtomicWriteStep::Write:
      return "write";
    case AtomicWriteStep::SyncFile:
      return "fsync";
    case AtomicWriteStep::Close:
      return "close";
    case AtomicWriteStep::Rename:
      return "rename";
    case AtomicWriteStep::SyncDirectory:
      return "sync directory";
    }
    return "unknown";
  }

  struct AtomicWriteResult {
    bool ok = false;
    AtomicWriteStep failed_step = AtomicWriteStep::None;
    std::string error;
    // True when the rename landed. Only a directory-sync failure gets here
    // with ok false: the new contents are what a reader sees, and what's
    // missing is the promise that a power loss keeps them. Nothing can put
    // the old file back at that point, because the rename is what removed
    // it, so this says so instead of letting a caller assume the save
    // didn't happen.
    bool replaced = false;
    explicit operator bool() const { return ok; }
  };

  // Fault seam, because a full disk, a failing fsync, and a directory that
  // won't sync aren't things a test can arrange on the machine it runs on.
  // The hook is asked before each step and answers either nothing, meaning
  // go ahead, or the error that step should fail with, in which case the
  // writer takes its real failure path: it closes what it opened, removes
  // its own temp, and leaves whatever the rename hadn't reached yet alone.
  // Nothing is installed by default. It runs synchronously on the writing
  // thread and isn't safe to swap while writes are in flight.
  using AtomicWriteFaultHook =
      std::function<std::string(AtomicWriteStep, const fs::path &)>;
  static AtomicWriteFaultHook &atomic_write_fault_hook() {
    static AtomicWriteFaultHook hook;
    return hook;
  }
  static void set_atomic_write_fault_hook(AtomicWriteFaultHook hook) {
    atomic_write_fault_hook() = std::move(hook);
  }

  static AtomicWriteResult
  write_string_atomic_checked(const fs::path &path, std::string_view content) {
    namespace sys = files_plugin_internal;
    static std::atomic<unsigned long> counter{0};
    std::error_code ec;
    const auto injected = [&path](AtomicWriteStep step) {
      const auto &hook = atomic_write_fault_hook();
      return hook ? hook(step, path) : std::string();
    };
    if (!path.parent_path().empty())
      fs::create_directories(path.parent_path(), ec);

    fs::path tmp;
    int fd = -1;
    if (std::string why = injected(AtomicWriteStep::CreateTemp); !why.empty()) {
      log_warn("write_string_atomic: cannot create a temp beside {}: {}",
               path.string(), why);
      return {false, AtomicWriteStep::CreateTemp, why, false};
    }
    for (int attempt = 0; attempt < 100 && fd < 0; attempt++) {
      tmp = path;
      tmp += "." + std::to_string(sys::process_id()) + "." +
             std::to_string(counter++) + TEMP_SUFFIX;
      fd = sys::open_new(tmp);
      if (fd < 0 && errno != EEXIST)
        break;
    }
    if (fd < 0) {
      const std::string why = std::strerror(errno);
      log_warn("write_string_atomic: cannot create a temp beside {}: {}",
               path.string(), why);
      return {false, AtomicWriteStep::CreateTemp, why, false};
    }

    auto fail = [&](AtomicWriteStep step, const std::string &why) {
      if (fd >= 0)
        sys::close_fd(fd);
      fs::remove(tmp, ec);
      log_warn("write_string_atomic: {} failed for {}: {}",
               atomic_write_step_name(step), path.string(), why);
      return AtomicWriteResult{false, step, why, false};
    };

    if (std::string why = injected(AtomicWriteStep::CopyMode); !why.empty())
      return fail(AtomicWriteStep::CopyMode, why);
    if (std::string why = sys::copy_mode(path, fd); !why.empty())
      return fail(AtomicWriteStep::CopyMode, why);

    if (std::string why = injected(AtomicWriteStep::Write); !why.empty())
      return fail(AtomicWriteStep::Write, why);
    size_t done = 0;
    while (done < content.size()) {
      const long n =
          sys::write_some(fd, content.data() + done, content.size() - done);
      if (n < 0 && errno == EINTR)
        continue;
      if (n <= 0)
        return fail(AtomicWriteStep::Write, std::strerror(errno));
      done += static_cast<size_t>(n);
    }
    if (std::string why = injected(AtomicWriteStep::SyncFile); !why.empty())
      return fail(AtomicWriteStep::SyncFile, why);
    if (!sys::sync_fd(fd))
      return fail(AtomicWriteStep::SyncFile, std::strerror(errno));
    if (std::string why = injected(AtomicWriteStep::Close); !why.empty())
      return fail(AtomicWriteStep::Close, why);
    const bool closed = sys::close_fd(fd);
    fd = -1;
    if (!closed)
      return fail(AtomicWriteStep::Close, std::strerror(errno));
    if (std::string why = injected(AtomicWriteStep::Rename); !why.empty())
      return fail(AtomicWriteStep::Rename, why);
    if (std::string why = sys::replace_file(tmp, path); !why.empty())
      return fail(AtomicWriteStep::Rename, why);

    // The rename is durable only once the directory is. This used to warn
    // and answer true, which told a save system its save was safe on the
    // strength of a sync that had just failed.
    const fs::path dir =
        path.parent_path().empty() ? fs::path(".") : path.parent_path();
    std::string why = injected(AtomicWriteStep::SyncDirectory);
    if (why.empty())
      why = sys::sync_dir(dir);
    if (!why.empty()) {
      log_warn("write_string_atomic: wrote {} but fsync of {} failed: {}",
               path.string(), dir.string(), why);
      return {false, AtomicWriteStep::SyncDirectory, why, true};
    }
    return {true, AtomicWriteStep::None, "", true};
  }

  static bool write_string_atomic(const fs::path &path,
                                  std::string_view content) {
    return write_string_atomic_checked(path, content).ok;
  }

  // One process at a time around a save slot.
  //
  // The lock lives on an empty <slot>.afh-lock file beside the slot, never
  // on the save itself, because the atomic writer replaces that file by
  // rename and a lock on the old inode would protect nothing. Hold the
  // SlotLock for as long as the slot is yours; dropping it releases the
  // lock, and so does dying, which is the property that makes an operating
  // system lock worth having over a flag file a crash would leave behind.
  // The lock file stays on disk afterwards on purpose. Deleting it on the
  // way out is the classic race: the next process can create a new inode
  // and lock that while a third still holds the old one.
  //
  // Advisory on POSIX, so it keeps honest processes apart and does nothing
  // about one that doesn't ask. Windows has no flock, so the lock there is
  // the CRT's _locking over one byte, which is mandatory rather than
  // advisory and otherwise behaves the same; files_plugin_internal says
  // more. The web can't do any of this -- there's one process and no file
  // locking worth the name -- so it answers Unsupported rather than handing
  // back a lock that locks nothing.
  enum class SlotLockStatus { Locked, HeldByAnother, Unsupported, Failed };

  struct SlotLock {
    SlotLockStatus status = SlotLockStatus::Failed;
    std::string error;
    fs::path lock_path;

    SlotLock() = default;
    SlotLock(const SlotLock &) = delete;
    SlotLock &operator=(const SlotLock &) = delete;
    SlotLock(SlotLock &&other) noexcept
        : status(other.status), error(std::move(other.error)),
          lock_path(std::move(other.lock_path)), fd_(other.fd_) {
      other.fd_ = -1;
      other.status = SlotLockStatus::Failed;
    }
    SlotLock &operator=(SlotLock &&other) noexcept {
      if (this != &other) {
        unlock();
        status = other.status;
        error = std::move(other.error);
        lock_path = std::move(other.lock_path);
        fd_ = other.fd_;
        other.fd_ = -1;
        other.status = SlotLockStatus::Failed;
      }
      return *this;
    }
    ~SlotLock() { unlock(); }

    bool locked() const { return status == SlotLockStatus::Locked && fd_ >= 0; }
    explicit operator bool() const { return locked(); }

    void unlock() {
      if (fd_ < 0)
        return;
      files_plugin_internal::unlock_fd(fd_);
      files_plugin_internal::close_fd(fd_);
      fd_ = -1;
      status = SlotLockStatus::Failed;
    }

  private:
    friend struct files;
    int fd_ = -1;
  };

  static fs::path slot_lock_path(const fs::path &slot) {
    fs::path lock = slot;
    lock += ".afh-lock";
    return lock;
  }

  // Never waits. HeldByAnother is the answer a game turns into "this slot
  // is open in another copy of the game", which is why it isn't folded into
  // Failed beside a missing directory.
  static SlotLock try_lock_slot(const fs::path &slot) {
    SlotLock result;
    result.lock_path = slot_lock_path(slot);
    if (slot.empty() || !slot.has_filename()) {
      result.error = "not a usable slot path";
      return result;
    }
#ifdef __EMSCRIPTEN__
    result.status = SlotLockStatus::Unsupported;
    result.error = "the web has one process and no file locking";
    return result;
#else
    std::error_code ec;
    if (!slot.parent_path().empty())
      fs::create_directories(slot.parent_path(), ec);
    const int fd = files_plugin_internal::open_lock_file(result.lock_path);
    if (fd < 0) {
      result.error = std::strerror(errno);
      return result;
    }
    if (files_plugin_internal::try_lock_fd(fd) != 0) {
      const int err = errno;
      files_plugin_internal::close_fd(fd);
      result.status = files_plugin_internal::lock_was_contended(err)
                          ? SlotLockStatus::HeldByAnother
                          : SlotLockStatus::Failed;
      result.error = std::strerror(err);
      return result;
    }
    result.fd_ = fd;
    result.status = SlotLockStatus::Locked;
    return result;
#endif
  }

  // Waits for the slot. Polling try_lock_slot, because _LK_LOCK on Windows
  // gives up after about ten seconds and a save system that silently stops
  // waiting is worse than one that wakes fifty times a second while another
  // process finishes.
  static SlotLock lock_slot(const fs::path &slot) {
    while (true) {
      SlotLock lock = try_lock_slot(slot);
      if (lock.status != SlotLockStatus::HeldByAnother)
        return lock;
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
  }

  // Virtual-file seam: registered callbacks serve bytes/text for paths
  // before disk is consulted (asset packs, embedded resources). Return
  // nullopt to fall through to disk.
  using LoadDataCallback =
      std::function<std::optional<std::vector<std::uint8_t>>(const fs::path &)>;
  using LoadTextCallback =
      std::function<std::optional<std::string>(const fs::path &)>;
  static LoadDataCallback &load_data_callback() {
    static LoadDataCallback cb;
    return cb;
  }
  static LoadTextCallback &load_text_callback() {
    static LoadTextCallback cb;
    return cb;
  }
  static void set_load_file_data_callback(LoadDataCallback cb) {
    load_data_callback() = std::move(cb);
  }
  static void set_load_file_text_callback(LoadTextCallback cb) {
    load_text_callback() = std::move(cb);
  }

  static bool file_exists(const fs::path &path) {
    if (auto &cb = load_data_callback(); cb && cb(path))
      return true;
    if (auto &cb = load_text_callback(); cb && cb(path))
      return true;
    std::error_code ec;
    return fs::is_regular_file(path, ec);
  }

  static bool directory_exists(const fs::path &path) {
    std::error_code ec;
    return fs::is_directory(path, ec);
  }

  static std::optional<std::vector<std::uint8_t>>
  read_bytes(const fs::path &path) {
    if (auto &cb = load_data_callback(); cb) {
      if (auto served = cb(path))
        return served;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in)
      return std::nullopt;
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)),
                                    std::istreambuf_iterator<char>());
    if (in.bad())
      return std::nullopt;
    return bytes;
  }

  // Whole file, or nullopt if missing/unreadable.
  static std::optional<std::string> read_string(const fs::path &path) {
    if (auto &cb = load_text_callback(); cb) {
      if (auto served = cb(path))
        return served;
    }
    if (auto bytes = read_bytes(path))
      return std::string(bytes->begin(), bytes->end());
    return std::nullopt;
  }

  static std::optional<std::vector<std::uint8_t>>
  load_file_data(const fs::path &path) {
    return read_bytes(path);
  }

  static std::optional<std::string> load_file_text(const fs::path &path) {
    return read_string(path);
  }

  static bool save_file_data(const fs::path &path,
                             std::span<const std::uint8_t> bytes) {
    return write_string_atomic(
        path, std::string_view(
                  reinterpret_cast<const char *>(bytes.data()), bytes.size()));
  }

  static bool save_file_text(const fs::path &path, std::string_view text) {
    return write_string_atomic(path, text);
  }

  // A recoverable group of file writes, for saves where several files only
  // make sense together -- a submitted sheet and the progress file that
  // counts it, say. If the files can honestly become one blob,
  // write_string_atomic alone is simpler and cheaper. This exists for when
  // they can't.
  //
  // write_file_group commits before it touches any member. It writes a
  // journal holding every member's full new contents through
  // write_string_atomic, and that rename, followed by a checked directory
  // sync, is the commit point. A commit marker and checksum close the
  // journal so recovery can tell a complete one from a damaged one. Only
  // then does the writer replace the members one at a time, sync their
  // directories, and retire the journal. Because the journal carries whole
  // files rather than deltas, replaying it any number of times lands on the
  // same contents, so a submission can't be counted twice.
  //
  // Call recover_file_group before loading the files, and load them only
  // when it returns Clean or Recovered. Clean means no journal was pending,
  // while Recovered means a group that died partway was finished. Corrupt
  // and Unsupported mean the journal couldn't be trusted: recovery touched
  // nothing and kept the journal byte for byte, because guessing could
  // resurrect a pair that never existed together. Failed means the journal
  // is valid but replay couldn't finish yet, so the pair on disk may still
  // be a mixture and a later recovery can complete it.
  //
  // False from write_file_group doesn't mean the previous files survive.
  // Before the commit they do, untouched, but a failure after it leaves the
  // journal in place for recovery to finish the new group. A pending or
  // damaged journal from an earlier group is never overwritten: a valid one
  // replays first, and a damaged one makes the write refuse.
  //
  // One journal path names one group. Give each save slot its own, keep
  // groups from sharing members, and let one process own a journal at a
  // time; calls serialize within a process, but there's no cross-process
  // lock. Members are whole-file writes only, so deleting a file as part of
  // a group isn't expressible. The journal holds a copy of every member in
  // memory and on disk until the group finishes.
  //
  // The web gets the same protocol and a weaker promise. Nothing here
  // mounts persistent storage, and the default save and config directories
  // live in memory, so a reload loses journal and members alike rather than
  // recovering either. A host that mounts its own persistent filesystem
  // still owns when that filesystem syncs, which this code can't see or
  // wait for. Within a session a failed group recovers as it does natively;
  // across reloads there's no atomicity to claim.
  struct FileGroupWrite {
    fs::path path;
    std::string content; // whole new contents, binary-safe
  };

  enum class FileGroupRecovery { Clean, Recovered, Corrupt, Unsupported, Failed };

  // Boundaries a process can die between, in the order the writer reaches
  // them. Recovery replays from TargetApplied onward.
  enum class FileGroupStage {
    BeforeJournal,
    JournalCommitted,
    TargetApplied, // index names the member just replaced
    TargetsSynced,
    JournalRemoved,
  };

  // Test seam for kill-between-stages coverage, since timing a real kill
  // into these windows isn't reliable. The hook runs synchronously under
  // the group lock, so it must not call write_file_group or
  // recover_file_group itself. The index is meaningful for TargetApplied
  // only. Nothing is installed by default.
  using FileGroupStageHook =
      std::function<void(FileGroupStage, std::size_t)>;
  static void set_file_group_stage_hook(FileGroupStageHook hook) {
    file_group_stage_hook() = std::move(hook);
  }

  static bool write_file_group(const fs::path &journal_path,
                               const std::vector<FileGroupWrite> &writes) {
    std::lock_guard<std::mutex> lock(file_group_mutex());
    const auto journal = file_group_normalize(journal_path);
    if (!journal) {
      log_warn("write_file_group: {} is not a usable journal path",
               journal_path.string());
      return false;
    }
    std::vector<FileGroupWrite> group;
    group.reserve(writes.size());
    for (const auto &write : writes) {
      const auto path = file_group_normalize(write.path);
      if (!path) {
        log_warn("write_file_group: {} is not a usable member path",
                 write.path.string());
        return false;
      }
      group.push_back({*path, write.content});
    }
    if (const std::string why = file_group_validate(*journal, group);
        !why.empty()) {
      log_warn("write_file_group: {}", why);
      return false;
    }

    const FileGroupRecovery pending = recover_file_group_locked(*journal);
    if (pending != FileGroupRecovery::Clean &&
        pending != FileGroupRecovery::Recovered) {
      log_warn("write_file_group: refusing to write over the journal at {}",
               journal->string());
      return false;
    }

    std::error_code ec;
    for (const auto &write : group) {
      if (fs::is_directory(write.path, ec)) {
        log_warn("write_file_group: {} is a directory", write.path.string());
        return false;
      }
      ec.clear();
    }
    if (const std::string why = file_group_ensure_parent(*journal);
        !why.empty()) {
      log_warn("write_file_group: {}", why);
      return false;
    }
    for (const auto &write : group) {
      if (const std::string why = file_group_ensure_parent(write.path);
          !why.empty()) {
        log_warn("write_file_group: {}", why);
        return false;
      }
    }

    file_group_notify(FileGroupStage::BeforeJournal);
    if (!write_string_atomic(*journal, file_group_encode(group)))
      return false;
    // The writer checks its directory sync now, so this second one is belt
    // and braces on the commit point. Keep it: no member may move until the
    // journal's rename is durable, and that promise shouldn't depend on a
    // detail of a function two hundred lines up.
    if (const std::string why =
            file_group_sync_dir(file_group_parent(*journal));
        !why.empty()) {
      log_warn("write_file_group: journal at {} isn't durable ({}), so no "
               "member was touched",
               journal->string(), why);
      return false;
    }
    file_group_notify(FileGroupStage::JournalCommitted);
    return file_group_apply(*journal, group);
  }

  static FileGroupRecovery recover_file_group(const fs::path &journal_path) {
    std::lock_guard<std::mutex> lock(file_group_mutex());
    const auto journal = file_group_normalize(journal_path);
    if (!journal) {
      log_warn("recover_file_group: {} is not a usable journal path",
               journal_path.string());
      return FileGroupRecovery::Failed;
    }
    return recover_file_group_locked(*journal);
  }

private:
  static constexpr std::string_view FILE_GROUP_PREFIX = "afterhours-file-group/";
  static constexpr std::string_view FILE_GROUP_COMMIT =
      "afterhours-file-group-commit\n";

  static std::mutex &file_group_mutex() {
    static std::mutex mutex;
    return mutex;
  }
  static FileGroupStageHook &file_group_stage_hook() {
    static FileGroupStageHook hook;
    return hook;
  }
  static void file_group_notify(FileGroupStage stage,
                                std::size_t index = static_cast<std::size_t>(-1)) {
    if (const auto &hook = file_group_stage_hook(); hook)
      hook(stage, index);
  }

  // Absolute at write time, so recovery finds the same files even when the
  // next process starts somewhere else. Lexical only: resolving symlinks
  // would change which file a member names, since the atomic rename
  // replaces a symlink rather than following it.
  static std::optional<fs::path> file_group_normalize(const fs::path &path) {
    if (path.empty())
      return std::nullopt;
    std::error_code ec;
    const fs::path normal = fs::absolute(path, ec).lexically_normal();
    if (ec || !normal.has_filename())
      return std::nullopt;
    return normal;
  }

  static bool file_group_same_path(const fs::path &a, const fs::path &b) {
    if (a == b)
      return true;
    std::error_code ec;
    return fs::equivalent(a, b, ec);
  }

  static std::string file_group_validate(const fs::path &journal,
                                         const std::vector<FileGroupWrite> &group) {
    if (group.empty())
      return "a file group needs at least one member";
    for (std::size_t i = 0; i < group.size(); i++) {
      if (file_group_same_path(journal, group[i].path))
        return group[i].path.string() + " is the journal itself";
      for (std::size_t j = 0; j < i; j++)
        if (file_group_same_path(group[j].path, group[i].path))
          return group[i].path.string() + " appears twice in one group";
    }
    return {};
  }

  static fs::path file_group_parent(const fs::path &path) {
    const fs::path parent = path.parent_path();
    return parent.empty() ? fs::path(".") : parent;
  }

  static std::string file_group_sync_dir(const fs::path &dir) {
#ifdef __EMSCRIPTEN__
    // The save directories live in memory and this code doesn't own any
    // persistent mount's sync, so fsync here would prove nothing.
    (void)dir;
    return {};
#else
    return files_plugin_internal::sync_dir(dir);
#endif
  }

  // A directory created for a first save needs its own entry synced, not
  // just its contents. Otherwise a power loss can drop the whole directory
  // after the journal that explained it has already been retired.
  static std::string file_group_ensure_parent(const fs::path &path) {
    const fs::path dir = file_group_parent(path);
    std::error_code ec;
    if (fs::is_directory(dir, ec))
      return {};
    std::vector<fs::path> missing;
    fs::path at = dir;
    while (true) {
      ec.clear();
      if (at.empty() || fs::exists(at, ec))
        break;
      missing.push_back(at);
      if (at.parent_path() == at)
        break;
      at = at.parent_path();
    }
    ec.clear();
    fs::create_directories(dir, ec);
    if (!fs::is_directory(dir, ec))
      return "cannot create " + dir.string() +
             (ec ? ": " + ec.message() : "");
    for (const auto &created : missing)
      if (const std::string why =
              file_group_sync_dir(file_group_parent(created));
          !why.empty())
        return "cannot sync " + file_group_parent(created).string() + ": " +
               why;
    return {};
  }

  // Corruption detection, not tamper evidence. Any changed byte changes the
  // result, which is all the journal needs from it.
  static std::uint64_t file_group_checksum(std::string_view bytes) {
    std::uint64_t hash = 14695981039346656037ull; // FNV-1a 64
    for (const char c : bytes) {
      hash ^= static_cast<unsigned char>(c);
      hash *= 1099511628211ull;
    }
    return hash;
  }

  static void file_group_append_u64(std::string &out, std::uint64_t value) {
    for (int i = 0; i < 8; i++)
      out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
  }

  static std::optional<std::uint64_t>
  file_group_read_u64(std::string_view bytes, std::size_t &pos,
                      std::size_t end) {
    if (pos > end || end - pos < 8)
      return std::nullopt;
    std::uint64_t value = 0;
    for (int i = 0; i < 8; i++)
      value |= static_cast<std::uint64_t>(
                   static_cast<unsigned char>(bytes[pos + i]))
               << (8 * i);
    pos += 8;
    return value;
  }

  static std::optional<std::string_view>
  file_group_read_field(std::string_view bytes, std::size_t &pos,
                        std::size_t end) {
    const auto length = file_group_read_u64(bytes, pos, end);
    if (!length || *length > end - pos)
      return std::nullopt;
    const std::string_view field =
        bytes.substr(pos, static_cast<std::size_t>(*length));
    pos += static_cast<std::size_t>(*length);
    return field;
  }

  // afterhours-file-group/1\n, member count, then a length-prefixed UTF-8
  // path and contents for each member, then the commit marker and a checksum
  // over everything before it. Paths travel as UTF-8 because string() would
  // lose them through the ANSI code page on Windows.
  static std::string file_group_encode(const std::vector<FileGroupWrite> &group) {
    std::string out = std::string(FILE_GROUP_PREFIX) + "1\n";
    std::size_t total = out.size() + FILE_GROUP_COMMIT.size() + 16;
    for (const auto &write : group)
      total += write.path.u8string().size() + write.content.size() + 16;
    out.reserve(total);
    file_group_append_u64(out, group.size());
    for (const auto &write : group) {
      const std::u8string path = write.path.u8string();
      file_group_append_u64(out, path.size());
      out.append(reinterpret_cast<const char *>(path.data()), path.size());
      file_group_append_u64(out, write.content.size());
      out.append(write.content);
    }
    out.append(FILE_GROUP_COMMIT);
    const std::uint64_t checksum = file_group_checksum(out);
    file_group_append_u64(out, checksum);
    return out;
  }

  struct FileGroupJournal {
    FileGroupRecovery error = FileGroupRecovery::Clean; // Clean means valid
    std::string why;
    std::vector<FileGroupWrite> writes;
  };

  static FileGroupJournal file_group_decode(const fs::path &journal,
                                            std::string_view bytes) {
    FileGroupJournal result;
    auto refuse = [&](FileGroupRecovery error, std::string why) {
      result.error = error;
      result.why = std::move(why);
      result.writes.clear();
      return result;
    };
    if (!bytes.starts_with(FILE_GROUP_PREFIX))
      return refuse(FileGroupRecovery::Corrupt, "not a file group journal");
    // The version comes before the checksum check on purpose: a journal
    // from a newer library won't validate under this one's rules, and
    // calling it corrupt would be a lie about the player's save.
    const std::size_t newline = bytes.find('\n');
    if (newline == std::string_view::npos)
      return refuse(FileGroupRecovery::Corrupt, "the header is truncated");
    const std::string_view version =
        bytes.substr(FILE_GROUP_PREFIX.size(),
                     newline - FILE_GROUP_PREFIX.size());
    if (version != "1") {
      const bool numeric =
          !version.empty() &&
          version.find_first_not_of("0123456789") == std::string_view::npos;
      return refuse(numeric ? FileGroupRecovery::Unsupported
                            : FileGroupRecovery::Corrupt,
                    "journal version " + std::string(version) +
                        " isn't one this library can replay");
    }

    const std::size_t trailer = FILE_GROUP_COMMIT.size() + 8;
    if (bytes.size() < newline + 1 + trailer)
      return refuse(FileGroupRecovery::Corrupt, "the journal is truncated");
    const std::size_t entries_end = bytes.size() - trailer;
    if (bytes.substr(entries_end, FILE_GROUP_COMMIT.size()) !=
        FILE_GROUP_COMMIT)
      return refuse(FileGroupRecovery::Corrupt,
                    "the journal has no commit marker where one belongs");
    std::size_t at = bytes.size() - 8;
    const auto stored = file_group_read_u64(bytes, at, bytes.size());
    if (!stored ||
        *stored != file_group_checksum(bytes.substr(0, bytes.size() - 8)))
      return refuse(FileGroupRecovery::Corrupt, "the checksum doesn't match");

    std::size_t pos = newline + 1;
    const auto count = file_group_read_u64(bytes, pos, entries_end);
    if (!count || *count == 0 || *count > (entries_end - pos) / 16)
      return refuse(FileGroupRecovery::Corrupt,
                    "the member count doesn't fit the journal");
    result.writes.reserve(static_cast<std::size_t>(*count));
    for (std::uint64_t i = 0; i < *count; i++) {
      const auto path = file_group_read_field(bytes, pos, entries_end);
      const auto content = file_group_read_field(bytes, pos, entries_end);
      if (!path || !content || path->empty())
        return refuse(FileGroupRecovery::Corrupt,
                      "a member doesn't fit the journal");
      std::u8string utf8;
      utf8.assign(reinterpret_cast<const char8_t *>(path->data()),
                  path->size());
      const fs::path named(utf8);
      if (!named.is_absolute())
        return refuse(FileGroupRecovery::Corrupt,
                      "a member path isn't absolute");
      const auto normal = file_group_normalize(named);
      if (!normal)
        return refuse(FileGroupRecovery::Corrupt,
                      "a member path isn't usable");
      result.writes.push_back({*normal, std::string(*content)});
    }
    if (pos != entries_end)
      return refuse(FileGroupRecovery::Corrupt,
                    "bytes remain after the last member");
    if (std::string why = file_group_validate(journal, result.writes);
        !why.empty())
      return refuse(FileGroupRecovery::Corrupt, std::move(why));
    return result;
  }

  // Shared by the writer and recovery, which is what makes replay the same
  // operation rather than a second implementation of it. Any failure keeps
  // the journal, since the members on disk may already be a mixture.
  static bool file_group_apply(const fs::path &journal,
                               const std::vector<FileGroupWrite> &group) {
    for (std::size_t i = 0; i < group.size(); i++) {
      if (!write_string_atomic(group[i].path, group[i].content)) {
        log_warn("file group: {} couldn't be written, so the journal at {} "
                 "stays for recovery",
                 group[i].path.string(), journal.string());
        return false;
      }
      file_group_notify(FileGroupStage::TargetApplied, i);
    }
    std::vector<fs::path> dirs;
    for (const auto &write : group) {
      const fs::path dir = file_group_parent(write.path);
      if (std::find(dirs.begin(), dirs.end(), dir) == dirs.end())
        dirs.push_back(dir);
    }
    for (const auto &dir : dirs) {
      if (const std::string why = file_group_sync_dir(dir); !why.empty()) {
        log_warn("file group: {} isn't durable ({}), so the journal at {} "
                 "stays for recovery",
                 dir.string(), why, journal.string());
        return false;
      }
    }
    file_group_notify(FileGroupStage::TargetsSynced);

    std::error_code ec;
    fs::remove(journal, ec);
    if (ec) {
      log_warn("file group: the journal at {} couldn't be retired: {}",
               journal.string(), ec.message());
      return false;
    }
    file_group_notify(FileGroupStage::JournalRemoved);
    // Not a failure: the members are durable, and a journal a power loss
    // brings back replays those same contents.
    if (const std::string why = file_group_sync_dir(file_group_parent(journal));
        !why.empty())
      log_warn("file group: retired {} but couldn't sync its directory: {}",
               journal.string(), why);
    return true;
  }

  static FileGroupRecovery recover_file_group_locked(const fs::path &journal) {
    std::error_code ec;
    const bool present = fs::exists(journal, ec);
    if (ec) {
      log_warn("recover_file_group: can't tell whether {} exists: {}",
               journal.string(), ec.message());
      return FileGroupRecovery::Failed;
    }
    if (!present) {
      ec.clear();
      if (fs::is_symlink(journal, ec)) {
        log_warn("recover_file_group: {} is a dangling link, not a journal",
                 journal.string());
        return FileGroupRecovery::Corrupt;
      }
      return FileGroupRecovery::Clean;
    }
    if (!fs::is_regular_file(journal, ec)) {
      log_warn("recover_file_group: {} isn't a regular file",
               journal.string());
      return FileGroupRecovery::Corrupt;
    }

    // Straight from disk, never through the virtual-file callbacks. An asset
    // pack shouldn't be able to invent a pending save or hide a real one.
    std::ifstream in(journal, std::ios::binary);
    if (!in) {
      log_warn("recover_file_group: {} couldn't be opened", journal.string());
      return FileGroupRecovery::Failed;
    }
    const std::string bytes((std::istreambuf_iterator<char>(in)),
                            std::istreambuf_iterator<char>());
    if (in.bad()) {
      log_warn("recover_file_group: reading {} failed", journal.string());
      return FileGroupRecovery::Failed;
    }

    // The whole journal validates before any member moves, so a damaged one
    // can't half-apply itself on the way to being refused.
    const FileGroupJournal decoded = file_group_decode(journal, bytes);
    if (decoded.error != FileGroupRecovery::Clean) {
      log_warn("recover_file_group: {} can't be replayed ({}), so nothing "
               "was touched",
               journal.string(), decoded.why);
      return decoded.error;
    }
    if (const std::string why =
            file_group_sync_dir(file_group_parent(journal));
        !why.empty()) {
      log_warn("recover_file_group: {} isn't durable ({}), so no member was "
               "touched",
               journal.string(), why);
      return FileGroupRecovery::Failed;
    }
    for (const auto &write : decoded.writes) {
      if (const std::string why = file_group_ensure_parent(write.path);
          !why.empty()) {
        log_warn("recover_file_group: {}", why);
        return FileGroupRecovery::Failed;
      }
    }
    return file_group_apply(journal, decoded.writes)
               ? FileGroupRecovery::Recovered
               : FileGroupRecovery::Failed;
  }

public:

  static bool is_file_dropped() { return file_drop::has_dropped_files(); }
  static std::vector<std::string> load_dropped_files() {
    return file_drop::peek_dropped_files();
  }
  static void unload_dropped_files() { (void)file_drop::take_dropped_files(); }

  static long temp_writer_pid(std::string_view stem) {
    const size_t n_dot = stem.rfind('.');
    if (n_dot == std::string_view::npos || n_dot == 0)
      return 0;
    const size_t pid_dot = stem.rfind('.', n_dot - 1);
    if (pid_dot == std::string_view::npos)
      return 0;
    const std::string_view n_part = stem.substr(n_dot + 1);
    const std::string_view pid_part =
        stem.substr(pid_dot + 1, n_dot - pid_dot - 1);
    unsigned long n = 0;
    long pid = 0;
    const auto n_end = n_part.data() + n_part.size();
    const auto pid_end = pid_part.data() + pid_part.size();
    if (n_part.empty() || std::from_chars(n_part.data(), n_end, n).ptr != n_end)
      return 0;
    if (pid_part.empty() ||
        std::from_chars(pid_part.data(), pid_end, pid).ptr != pid_end)
      return 0;
    return pid;
  }

  // Delete one slot's leftover temps, for a game wiping that slot. This is
  // the verb rockbottom didn't have, so its wipe knew the suffix by name and
  // would have kept knowing an old name if the writer ever changed it.
  //
  // Only this target's temps go: the writer's own <slot>.<pid>.<n> names and
  // the legacy fixed name, in the slot's directory and nowhere else. The
  // save, its backup, its lock file, a neighbouring slot's temps, and a
  // caller's own .tmp all stay. Unlike sweep_temp_files it doesn't spare a
  // live writer's temp, because wiping a slot is something you do while
  // holding lock_slot, when a live writer for this slot would be you. Call
  // it unlocked and you can delete a temp another process is about to
  // rename, which turns its save into a failed rename rather than a corrupt
  // file, but is still not something to do on purpose.
  static int remove_temp_files_for(const fs::path &path) {
    std::error_code ec;
    const fs::path dir =
        path.parent_path().empty() ? fs::path(".") : path.parent_path();
    const std::string target = path.filename().string();
    if (target.empty() || !fs::is_directory(dir, ec))
      return 0;
    const std::string suffix = TEMP_SUFFIX;
    int removed = 0;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end;
         it.increment(ec)) {
      if (!it->is_regular_file(ec)) {
        ec.clear();
        continue;
      }
      const std::string name = it->path().filename().string();
      if (name.size() < target.size() + suffix.size() ||
          name.compare(0, target.size(), target) != 0 ||
          name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0)
        continue;
      // What sits between the target and the suffix has to be exactly the
      // writer's .<pid>.<n>, or nothing at all for the legacy name. Exact
      // matters: a looser check would let save.json claim the temps of
      // save.json.bak, and save claim save2's.
      const std::string_view middle(name.data() + target.size(),
                                    name.size() - target.size() - suffix.size());
      const auto digits = [](std::string_view part) {
        unsigned long value = 0;
        return !part.empty() &&
               std::from_chars(part.data(), part.data() + part.size(), value).ptr ==
                   part.data() + part.size();
      };
      if (!middle.empty()) {
        const size_t second_dot = middle.find('.', 1);
        if (middle.front() != '.' || second_dot == std::string_view::npos ||
            !digits(middle.substr(1, second_dot - 1)) ||
            !digits(middle.substr(second_dot + 1)))
          continue;
      }
      std::error_code rm;
      if (fs::remove(it->path(), rm))
        removed++;
    }
    return removed;
  }

  // Delete leftover temps under `dir`. init() runs it over the config and save
  // dirs. Never recovers data from them: a half-written and a complete temp are
  // indistinguishable, so promoting one could overwrite good data.
  static int sweep_temp_files(const fs::path &dir) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec))
      return 0;
    int removed = 0;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end;
         it.increment(ec)) {
      if (!it->is_regular_file(ec))
        continue;
      const std::string name = it->path().filename().string();
      if (name.size() <= strlen(TEMP_SUFFIX))
        continue;
      if (name.compare(name.size() - strlen(TEMP_SUFFIX),
                       strlen(TEMP_SUFFIX), TEMP_SUFFIX) != 0)
        continue;
      const long pid =
          temp_writer_pid(name.substr(0, name.size() - strlen(TEMP_SUFFIX)));
      if (pid > 0 && files_plugin_internal::process_alive(pid))
        continue;
      std::error_code rm;
      if (fs::remove(it->path(), rm))
        removed++;
    }
    if (removed > 0)
      log_info("swept {} leftover temp file(s) from {}", removed, dir.string());
    return removed;
  }
};

// Compile-time verification that files satisfies the PluginCore concept
static_assert(developer::PluginCore<files>,
              "files must implement the core plugin interface");

struct FilesPlugin {
  std::string game_name{};
  std::string root_folder = "resources";

  void install(PluginContext &ctx) const {
    ctx.ensure_singleton<files::ProvidesResourcePaths>(game_name, root_folder);
  }
};
static_assert(InstallablePlugin<FilesPlugin>);

} // namespace afterhours
