#pragma once

// Specialize enum_table_for<E> beside enum.

#include <cstddef>
#include <optional>
#include <string_view>

namespace afterhours {

template <typename E> struct enum_table_for;

namespace enum_table {

template <typename E> struct Entry {
  E value;
  std::string_view name;
};

// Empty if absent, as magic_enum.
template <typename E, std::size_t N>
constexpr std::string_view name_of(const Entry<E> (&table)[N], E value) {
  for (const auto &entry : table)
    if (entry.value == value)
      return entry.name;
  return {};
}

template <typename E, std::size_t N>
constexpr std::optional<std::size_t> find_index(const Entry<E> (&table)[N],
                                                E value) {
  for (std::size_t i = 0; i < N; i++)
    if (table[i].value == value)
      return i;
  return std::nullopt;
}

template <typename E, std::size_t N>
constexpr std::size_t index_of(const Entry<E> (&table)[N], E value) {
  return find_index(table, value).value_or(0);
}

template <typename E, std::size_t N>
constexpr std::optional<E> from_name(const Entry<E> (&table)[N],
                                     std::string_view name) {
  for (const auto &entry : table)
    if (entry.name == name)
      return entry.value;
  return std::nullopt;
}

}
}
