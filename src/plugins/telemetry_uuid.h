#pragma once

// Anonymous UUID v4s for telemetry, from the operating system's
// cryptographic random source. This header stays free of the ECS so the
// native transport units and cross-compiles can reach it cheaply, and it
// names the platform calls itself rather than dragging windows.h (and its
// macros) into every game that includes telemetry.h.

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#if defined(__APPLE__)
#include <cstdlib>
#elif defined(__EMSCRIPTEN__)
#include <unistd.h>
#elif defined(_WIN32)
#if defined(_MSC_VER)
#pragma comment(lib, "bcrypt.lib")
#endif
extern "C" __declspec(dllimport) long __stdcall BCryptGenRandom(
    void *, unsigned char *, unsigned long, unsigned long);
#elif defined(__linux__)
#include <cerrno>
#include <sys/random.h>
#else
#include <cstdio>
#endif

namespace afterhours::telemetry_uuid {

// Fills `size` bytes and answers whether it managed. Games normally leave
// this empty; tests inject one so a UUID is an assertion, not a dice roll.
using EntropySource = std::function<bool(std::uint8_t *, std::size_t)>;

inline bool system_entropy(std::uint8_t *bytes, std::size_t size) {
  if (!bytes || size == 0) return false;
#if defined(__APPLE__)
  arc4random_buf(bytes, size);  // kernel-seeded, and it cannot fail
  return true;
#elif defined(__EMSCRIPTEN__)
  // getentropy sits on crypto.getRandomValues in the Emscripten runtime.
  return size <= 256 && ::getentropy(bytes, size) == 0;
#elif defined(_WIN32)
  constexpr unsigned long use_system_preferred_rng = 0x00000002ul;
  return BCryptGenRandom(nullptr, bytes, static_cast<unsigned long>(size),
                         use_system_preferred_rng) == 0;
#elif defined(__linux__)
  std::size_t done = 0;
  while (done < size) {
    const ssize_t got = ::getrandom(bytes + done, size - done, 0);
    if (got < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    if (got == 0) return false;
    done += static_cast<std::size_t>(got);
  }
  return true;
#else
  std::FILE *file = std::fopen("/dev/urandom", "rb");
  if (!file) return false;
  const std::size_t got = std::fread(bytes, 1, size, file);
  std::fclose(file);
  return got == size;
#endif
}

inline std::string format_v4(std::array<std::uint8_t, 16> bytes) {
  bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0f) | 0x40);
  bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3f) | 0x80);
  static constexpr char hex[] = "0123456789abcdef";
  std::string out;
  out.reserve(36);
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) out.push_back('-');
    out.push_back(hex[bytes[i] >> 4]);
    out.push_back(hex[bytes[i] & 0x0f]);
  }
  return out;
}

// No value when entropy fails. Telemetry then refuses events rather than
// falling back to a clock, a device name, or anything else that could
// identify a person or repeat across installs.
inline std::optional<std::string>
generate_v4(const EntropySource &entropy = {}) {
  std::array<std::uint8_t, 16> bytes{};
  const bool ok = entropy ? entropy(bytes.data(), bytes.size())
                          : system_entropy(bytes.data(), bytes.size());
  if (!ok) return std::nullopt;
  return format_v4(bytes);
}

inline bool is_v4(std::string_view text) {
  if (text.size() != 36) return false;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      if (c != '-') return false;
      continue;
    }
    const bool digit = c >= '0' && c <= '9';
    const bool lower = c >= 'a' && c <= 'f';
    const bool upper = c >= 'A' && c <= 'F';
    if (!digit && !lower && !upper) return false;
  }
  if (text[14] != '4') return false;
  const char variant = text[19];
  return variant == '8' || variant == '9' || variant == 'a' ||
         variant == 'b' || variant == 'A' || variant == 'B';
}

}  // namespace afterhours::telemetry_uuid
