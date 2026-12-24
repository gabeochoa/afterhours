#pragma once

// Names written down. Lite game enums, beside the enum:
// template <> struct afterhours::enum_table_for<MyAction> {
//   static constexpr afterhours::enum_table::Entry<MyAction> values[] = {{MyAction::None, "None"}}; };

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

// Empty for a value the table does not hold, as magic_enum answered.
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

} // namespace enum_table
} // namespace afterhours
