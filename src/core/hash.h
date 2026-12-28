#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace afterhours {

inline constexpr std::uint64_t CORE_HASH_OFFSET_BASIS = 14695981039346656037ull;
inline constexpr std::uint64_t CORE_HASH_PRIME = 1099511628211ull;

[[nodiscard]] inline constexpr std::uint64_t
core_hash_update(std::uint64_t h, std::span<const std::uint8_t> bytes) {
  for (std::uint8_t b : bytes) { h ^= b; h *= CORE_HASH_PRIME; }
  return h;
}

[[nodiscard]] inline constexpr std::uint64_t
core_hash_update(std::uint64_t h, std::string_view text) {
  for (char c : text) { h ^= static_cast<std::uint8_t>(c); h *= CORE_HASH_PRIME; }
  return h;
}

[[nodiscard]] inline constexpr std::uint64_t core_hash(std::span<const std::uint8_t> bytes) {
  return core_hash_update(CORE_HASH_OFFSET_BASIS, bytes);
}

} // namespace afterhours
