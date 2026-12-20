#pragma once

// Names for the library's own enums, written down.
//
// magic_enum is for enums a game supplies, where the library cannot know the
// enumerators. For its own it scans -128 to 128 in every TU that asks for a
// name: seven library enums were about 0.52s of instantiation self-time in
// hello, and the header itself parses in 0.009s, so the scan is the whole
// cost. A table beside the enum costs nothing to instantiate and says what
// the spellings are, which matters where they reach a file or a test script.
//
// The tables can drift from the enums, so tests/enum_table_test.cpp holds
// each one against magic_enum, where the scan is paid once.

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
