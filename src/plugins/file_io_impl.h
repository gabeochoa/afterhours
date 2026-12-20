#pragma once

// The seam's bodies, and the platform spelling under them: POSIX fd
// work with a full fsync where the platform has one, Win32 wide paths
// and MoveFileExW where it does not. Included by file_io.h in
// header-only mode, and by src/lib/file_io.cpp in compiled mode.
// <fcntl.h>, <unistd.h> and <fstream> are here because only these
// bodies name them.

#include "file_io.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <utility>

#include "../logging.h"

#include <fcntl.h>

#ifdef _WIN32
#include <io.h>
#include <process.h>
#include <sys/stat.h>
extern "C" __declspec(dllimport) int __stdcall MoveFileExW(const wchar_t *,
                                                           const wchar_t *,
                                                           unsigned long);
extern "C" __declspec(dllimport) unsigned long __stdcall GetLastError();
#else
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace afterhours {
namespace file_io {
namespace detail {

#ifdef _WIN32
constexpr unsigned long MOVE_REPLACE_EXISTING = 0x1;
constexpr unsigned long MOVE_WRITE_THROUGH = 0x8;

AH_DEF long process_id() { return static_cast<long>(::_getpid()); }

AH_DEF int open_new(const fs::path &p) {
  return ::_wopen(p.c_str(),
                  _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY | _O_NOINHERIT,
                  _S_IREAD | _S_IWRITE);
}

AH_DEF long write_some(int fd, const char *data, size_t n) {
  return ::_write(fd, data,
                  static_cast<unsigned>(std::min<size_t>(n, 1u << 30)));
}

AH_DEF bool sync_fd(int fd) { return ::_commit(fd) == 0; }

AH_DEF bool close_fd(int fd) { return ::_close(fd) == 0; }

AH_DEF std::string replace_file(const fs::path &from, const fs::path &to) {
  if (MoveFileExW(from.c_str(), to.c_str(),
                  MOVE_REPLACE_EXISTING | MOVE_WRITE_THROUGH))
    return {};
  return "Win32 error " + std::to_string(GetLastError());
}

AH_DEF std::string sync_dir(const fs::path &) { return {}; }

AH_DEF std::string copy_mode(const fs::path &, int) { return {}; }
#else
AH_DEF long process_id() { return static_cast<long>(::getpid()); }

AH_DEF int open_new(const fs::path &p) {
  return ::open(p.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
}

AH_DEF long write_some(int fd, const char *data, size_t n) {
  return static_cast<long>(::write(fd, data, n));
}

AH_DEF bool sync_fd(int fd) {
#ifdef F_FULLFSYNC
  if (::fcntl(fd, F_FULLFSYNC) == 0)
    return true;
#endif
  return ::fsync(fd) == 0;
}

AH_DEF bool close_fd(int fd) { return ::close(fd) == 0; }

AH_DEF std::string replace_file(const fs::path &from, const fs::path &to) {
  if (::rename(from.c_str(), to.c_str()) == 0)
    return {};
  return std::strerror(errno);
}

AH_DEF std::string sync_dir(const fs::path &dir) {
  const int fd = ::open(dir.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    return std::strerror(errno);
  std::string err = sync_fd(fd) ? "" : std::strerror(errno);
  ::close(fd);
  return err;
}

AH_DEF std::string copy_mode(const fs::path &from, int fd) {
  struct stat existing {};
  if (::stat(from.c_str(), &existing) != 0)
    return {};
  if (::fchmod(fd, existing.st_mode & 07777) != 0)
    return std::strerror(errno);
  return {};
}
#endif
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
AH_DEF bool process_alive(long) { return false; }
#else
AH_DEF bool process_alive(long pid) {
  return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno != ESRCH;
}
#endif

} // namespace detail

AH_DEF LoadDataCallback &load_data_callback() {
  static LoadDataCallback cb;
  return cb;
}

AH_DEF LoadTextCallback &load_text_callback() {
  static LoadTextCallback cb;
  return cb;
}

AH_DEF bool write_string_atomic(const fs::path &path,
                                std::string_view content) {
  namespace sys = detail;
  static std::atomic<unsigned long> counter{0};
  std::error_code ec;
  if (!path.parent_path().empty())
    fs::create_directories(path.parent_path(), ec);

  fs::path tmp;
  int fd = -1;
  for (int attempt = 0; attempt < 100 && fd < 0; attempt++) {
    tmp = path;
    tmp += "." + std::to_string(sys::process_id()) + "." +
           std::to_string(counter++) + TEMP_SUFFIX;
    fd = sys::open_new(tmp);
    if (fd < 0 && errno != EEXIST)
      break;
  }
  if (fd < 0) {
    log_warn("write_string_atomic: cannot create a temp beside {}: {}",
             path.string(), std::strerror(errno));
    return false;
  }

  auto fail = [&](const char *step, const std::string &why) {
    if (fd >= 0)
      sys::close_fd(fd);
    fs::remove(tmp, ec);
    log_warn("write_string_atomic: {} failed for {}: {}", step,
             path.string(), why);
    return false;
  };

  if (std::string why = sys::copy_mode(path, fd); !why.empty())
    return fail("chmod", why);

  size_t done = 0;
  while (done < content.size()) {
    const long n =
        sys::write_some(fd, content.data() + done, content.size() - done);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      return fail("write", std::strerror(errno));
    done += static_cast<size_t>(n);
  }
  if (!sys::sync_fd(fd))
    return fail("fsync", std::strerror(errno));
  const bool closed = sys::close_fd(fd);
  fd = -1;
  if (!closed)
    return fail("close", std::strerror(errno));
  if (std::string why = sys::replace_file(tmp, path); !why.empty())
    return fail("rename", why);

  const fs::path dir =
      path.parent_path().empty() ? fs::path(".") : path.parent_path();
  if (std::string why = sys::sync_dir(dir); !why.empty())
    log_warn("write_string_atomic: wrote {} but fsync of {} failed: {}",
             path.string(), dir.string(), why);
  return true;
}

AH_DEF std::optional<std::vector<std::uint8_t>>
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

AH_DEF std::optional<std::string> read_string(const fs::path &path) {
  if (auto &cb = load_text_callback(); cb) {
    if (auto served = cb(path))
      return served;
  }
  if (auto bytes = read_bytes(path))
    return std::string(bytes->begin(), bytes->end());
  return std::nullopt;
}

} // namespace file_io
} // namespace afterhours
