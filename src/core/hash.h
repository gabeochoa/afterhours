#pragma once

#include <cstdint>
#include <span>

#include "../config.h"

namespace afterhours {

inline constexpr std::uint64_t CORE_HASH_OFFSET_BASIS = 14695981039346656037ull;
inline constexpr std::uint64_t CORE_HASH_PRIME = 1099511628211ull;

[[nodiscard]] std::uint64_t core_hash(std::span<const std::uint8_t> bytes);

} // namespace afterhours

#ifndef AH_COMPILED
#include "hash_impl.h"
#endif
