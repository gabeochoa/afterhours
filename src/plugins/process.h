#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <vector>

#include "../logging.h"

#if defined(_WIN32)
#include <process.h>
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#include <unistd.h>
#elif defined(__linux__)
#include <unistd.h>
#endif

namespace afterhours {
namespace process {

constexpr std::size_t EXEC_PATH_MAX_BYTES = 1048576;
constexpr char LINUX_DELETED_SUFFIX[] = " (deleted)";

inline std::string without_deleted_suffix(std::string path) {
  const std::string suffix(LINUX_DELETED_SUFFIX);
  if (path.size() >= suffix.size() &&
      path.compare(path.size() - suffix.size(), suffix.size(), suffix) == 0)
    path.erase(path.size() - suffix.size());
  return path;
}

inline std::optional<std::string> current_executable_path() {
  std::error_code ec;
#if defined(_WIN32)
  std::string buffer(MAX_PATH, '\0');
  for (;;) {
    const DWORD length =
        GetModuleFileNameA(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0)
      return std::nullopt;
    if (length < buffer.size()) {
      buffer.resize(length);
      break;
    }
    if (buffer.size() >= 32768)
      return std::nullopt;
    buffer.resize(buffer.size() * 2);
  }
  auto exe = std::filesystem::canonical(buffer, ec);
  if (ec)
    return std::nullopt;
  return exe.string();
#elif defined(__APPLE__)
  std::uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  if (size == 0)
    return std::nullopt;
  std::string buffer(size, '\0');
  if (_NSGetExecutablePath(buffer.data(), &size) != 0)
    return std::nullopt;
  auto exe = std::filesystem::canonical(buffer.c_str(), ec);
  if (ec)
    return std::nullopt;
  return exe.string();
#elif defined(__linux__)
  auto exe = std::filesystem::canonical("/proc/self/exe", ec);
  if (!ec)
    return exe.string();
  ec.clear();
  std::string buffer(1024, '\0');
  for (;;) {
    const ssize_t length =
        readlink("/proc/self/exe", buffer.data(), buffer.size());
    if (length < 0)
      return std::nullopt;
    if (static_cast<std::size_t>(length) < buffer.size())
      return without_deleted_suffix(
          std::string(buffer.data(), static_cast<std::size_t>(length)));
    if (buffer.size() >= EXEC_PATH_MAX_BYTES)
      return std::nullopt;
    buffer.resize(buffer.size() * 2, '\0');
  }
#else
  log_error("@notimplemented process::current_executable_path on this platform");
  return std::nullopt;
#endif
}

inline std::vector<const char *>
build_argv(const std::string &exe, std::span<const std::string> args) {
  std::vector<const char *> argv;
  argv.reserve(args.size() + 2);
  argv.push_back(exe.c_str());
  for (const auto &arg : args)
    argv.push_back(arg.c_str());
  argv.push_back(nullptr);
  return argv;
}

inline bool exec_overlay(const char *exe_path, const char *const *argv) {
#if defined(_WIN32)
  if (_spawnv(_P_OVERLAY, exe_path, argv) == -1)
    return false;
  _exit(0);
#elif defined(__APPLE__) || defined(__linux__)
  execv(exe_path, const_cast<char *const *>(argv));
  return false;
#else
  (void)exe_path;
  (void)argv;
  log_error("@notimplemented process::exec_overlay on this platform");
  return false;
#endif
}

inline bool relaunch_self(std::span<const std::string> args = {}) {
  const auto exe = current_executable_path();
  if (!exe)
    return false;
  auto argv = build_argv(*exe, args);
  return exec_overlay(exe->c_str(), argv.data());
}

} // namespace process
} // namespace afterhours
