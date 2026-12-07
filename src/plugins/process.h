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
  if (ec)
    return std::nullopt;
  return exe.string();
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

inline bool relaunch_self(std::span<const std::string> args = {}) {
  const auto exe = current_executable_path();
  if (!exe)
    return false;
  auto argv = build_argv(*exe, args);
#if defined(_WIN32)
  const intptr_t result = _spawnv(_P_OVERLAY, exe->c_str(), argv.data());
  if (result == -1)
    return false;
  _exit(0);
#elif defined(__APPLE__) || defined(__linux__)
  execv(exe->c_str(), const_cast<char *const *>(argv.data()));
  return false;
#else
  log_error("@notimplemented process::relaunch_self on this platform");
  return false;
#endif
}

} // namespace process
} // namespace afterhours
