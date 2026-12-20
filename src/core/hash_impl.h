#pragma once

#include "hash.h"

namespace afterhours {

AH_DEF std::uint64_t core_hash(std::span<const std::uint8_t> bytes) {
  std::uint64_t h = CORE_HASH_OFFSET_BASIS;
  for (std::uint8_t b : bytes) { h ^= b; h *= CORE_HASH_PRIME; }
  return h;
}

} // namespace afterhours
