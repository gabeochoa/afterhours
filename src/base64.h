#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace afterhours {

namespace base64_detail {
inline constexpr std::string_view ALPHABET =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
}

inline std::string base64_encode(std::string_view data) {
  constexpr std::string_view ALPHABET = base64_detail::ALPHABET;
  std::string out;
  out.reserve((data.size() + 2) / 3 * 4);
  for (std::size_t i = 0; i < data.size(); i += 3) {
    const std::size_t remain = data.size() - i;
    std::uint32_t v =
        static_cast<std::uint32_t>(static_cast<unsigned char>(data[i])) << 16;
    if (remain > 1)
      v |= static_cast<std::uint32_t>(static_cast<unsigned char>(data[i + 1]))
           << 8;
    if (remain > 2)
      v |= static_cast<unsigned char>(data[i + 2]);
    out.push_back(ALPHABET[(v >> 18) & 63]);
    out.push_back(ALPHABET[(v >> 12) & 63]);
    out.push_back(remain > 1 ? ALPHABET[(v >> 6) & 63] : '=');
    out.push_back(remain > 2 ? ALPHABET[v & 63] : '=');
  }
  return out;
}

inline std::string base64_encode(std::span<const std::uint8_t> data) {
  return base64_encode(std::string_view(
      reinterpret_cast<const char *>(data.data()), data.size()));
}

// Whitespace ignored: pasted, line-wrapped copies decode.
inline std::optional<std::string> base64_decode(std::string_view text) {
  std::string cleaned;
  cleaned.reserve(text.size());
  for (char c : text)
    if (c != ' ' && c != '\n' && c != '\r' && c != '\t')
      cleaned.push_back(c);
  if (cleaned.empty())
    return std::string{};
  if (cleaned.size() % 4 != 0)
    return std::nullopt;
  std::string out;
  out.reserve(cleaned.size() / 4 * 3);
  for (std::size_t i = 0; i < cleaned.size(); i += 4) {
    const bool last = i + 4 == cleaned.size();
    const int pad = cleaned[i + 3] == '=' ? (cleaned[i + 2] == '=' ? 2 : 1) : 0;
    if ((pad > 0 && !last) || cleaned[i] == '=' || cleaned[i + 1] == '=' ||
        (pad == 0 && cleaned[i + 2] == '='))
      return std::nullopt;
    std::uint32_t v = 0;
    for (int k = 0; k < 4; k++) {
      const char c = cleaned[i + static_cast<std::size_t>(k)];
      const std::size_t value =
          c == '=' ? 0 : base64_detail::ALPHABET.find(c);
      if (value == std::string_view::npos)
        return std::nullopt;
      v = (v << 6) | static_cast<std::uint32_t>(value);
    }
    // Padding bits must be zero, or two spellings decode alike.
    if ((pad == 1 && (v & 0xFF) != 0) || (pad == 2 && (v & 0xFFFF) != 0))
      return std::nullopt;
    out.push_back(static_cast<char>((v >> 16) & 0xFF));
    if (pad < 2)
      out.push_back(static_cast<char>((v >> 8) & 0xFF));
    if (pad < 1)
      out.push_back(static_cast<char>(v & 0xFF));
  }
  return out;
}

}
