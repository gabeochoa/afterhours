#pragma once

#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace afterhours {

inline constexpr char BASE64_ALPHABET[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

inline std::string base64_encode(std::string_view bytes) {
  std::string out;
  out.reserve((bytes.size() + 2) / 3 * 4);
  for (std::size_t i = 0; i < bytes.size(); i += 3) {
    std::uint32_t group = static_cast<unsigned char>(bytes[i]) << 16;
    if (i + 1 < bytes.size())
      group |= static_cast<unsigned char>(bytes[i + 1]) << 8;
    if (i + 2 < bytes.size())
      group |= static_cast<unsigned char>(bytes[i + 2]);
    out.push_back(BASE64_ALPHABET[(group >> 18) & 0x3F]);
    out.push_back(BASE64_ALPHABET[(group >> 12) & 0x3F]);
    out.push_back(i + 1 < bytes.size() ? BASE64_ALPHABET[(group >> 6) & 0x3F]
                                        : '=');
    out.push_back(i + 2 < bytes.size() ? BASE64_ALPHABET[group & 0x3F] : '=');
  }
  return out;
}

inline std::string base64_encode(std::span<const std::uint8_t> bytes) {
  if (bytes.empty())
    return {};
  return base64_encode(std::string_view(
      reinterpret_cast<const char *>(bytes.data()), bytes.size()));
}

// Strict: bad alphabet, length, or padding is nullopt, not a best effort.
inline std::optional<std::string> base64_decode(std::string_view encoded) {
  if (encoded.size() % 4 != 0)
    return std::nullopt;
  std::string out;
  out.reserve(encoded.size() / 4 * 3);
  for (std::size_t i = 0; i < encoded.size(); i += 4) {
    std::uint32_t group = 0;
    int padding = 0;
    for (std::size_t j = 0; j < 4; j++) {
      const char c = encoded[i + j];
      if (c == '=') {
        if (++padding > 2 || j < 2)
          return std::nullopt;
        group <<= 6;
        continue;
      }
      if (padding)
        return std::nullopt;
      const char *found = c ? std::strchr(BASE64_ALPHABET, c) : nullptr;
      if (!found)
        return std::nullopt;
      group = (group << 6) |
              static_cast<std::uint32_t>(found - BASE64_ALPHABET);
    }
    if (padding && i + 4 != encoded.size())
      return std::nullopt;
    for (int j = 0; j < 3 - padding; j++)
      out.push_back(static_cast<char>((group >> (16 - 8 * j)) & 0xFF));
  }
  return out;
}

} // namespace afterhours
