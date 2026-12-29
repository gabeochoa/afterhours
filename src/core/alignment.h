#pragma once

// Power-of-two alignment, without the arena attached.

#include <cstddef>

namespace afterhours::detail {

inline bool is_power_of_two(size_t value) {
  return value != 0 && (value & (value - 1)) == 0;
}

inline size_t align_up_value(size_t value, size_t alignment) {
  return (value + alignment - 1) & ~(alignment - 1);
}

} // namespace afterhours::detail
