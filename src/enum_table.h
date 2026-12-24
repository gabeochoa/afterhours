#pragma once

// Library enum names, written down; enum_table_test checks them vs magic_enum.

#include <cstddef>
#include <string_view>

namespace afterhours {
namespace enum_table {

template <typename E> struct Entry {
  E value;
  std::string_view name;
};

// Empty for a value the table does not hold, as magic_enum answered.
template <typename E, std::size_t N>
constexpr std::string_view name_of(const Entry<E> (&table)[N], E value) {
  for (const auto &entry : table)
    if (entry.value == value)
      return entry.name;
  return {};
}

template <typename E, std::size_t N>
constexpr std::size_t index_of(const Entry<E> (&table)[N], E value) {
  for (std::size_t i = 0; i < N; i++)
    if (table[i].value == value)
      return i;
  return 0;
}

} // namespace enum_table
} // namespace afterhours
