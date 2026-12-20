#pragma once

// The questions about a game's enum that a name cannot answer: how many
// enumerators there are, which one a value is, and the value a runtime
// string names.
//
// Ordinarily magic_enum answers them, as it always has, and a game owes the
// library nothing. The lite runtime profile has no magic_enum, so it reads
// the table the game declared in enum_table.h instead, and an enum with no
// table is a compile error naming what to write rather than a bitset of the
// wrong size. The library's own enums never come through here: their tables
// sit beside them and are read directly in both profiles.

#include <cstddef>
#include <iterator>
#include <optional>
#include <string_view>

#include "enum_table.h"

#ifndef AFTER_HOURS_LITE_RUNTIME
#if __has_include(<magic_enum/magic_enum.hpp>)
#include <magic_enum/magic_enum.hpp>
#else
#include "../vendor/magic_enum/magic_enum.hpp"
#endif
#endif

namespace afterhours {

namespace enum_detail {
template <typename E>
concept declared = requires { enum_table_for<E>::values; };
} // namespace enum_detail

template <typename E> constexpr std::size_t enum_count() {
#ifdef AFTER_HOURS_LITE_RUNTIME
  static_assert(enum_detail::declared<E>,
                "the lite runtime profile needs an "
                "afterhours::enum_table_for<E> table beside this enum; see "
                "src/enum_table.h");
  return std::size(enum_table_for<E>::values);
#else
  return magic_enum::enum_count<E>();
#endif
}

template <typename E>
constexpr std::optional<std::size_t> enum_index(E value) {
#ifdef AFTER_HOURS_LITE_RUNTIME
  static_assert(enum_detail::declared<E>,
                "the lite runtime profile needs an "
                "afterhours::enum_table_for<E> table beside this enum; see "
                "src/enum_table.h");
  return enum_table::find_index(enum_table_for<E>::values, value);
#else
  return magic_enum::enum_index<E>(value);
#endif
}

template <typename E>
constexpr std::optional<E> enum_from_name(std::string_view name) {
#ifdef AFTER_HOURS_LITE_RUNTIME
  static_assert(enum_detail::declared<E>,
                "the lite runtime profile needs an "
                "afterhours::enum_table_for<E> table beside this enum; see "
                "src/enum_table.h");
  return enum_table::from_name(enum_table_for<E>::values, name);
#else
  return magic_enum::enum_cast<E>(name);
#endif
}

template <typename E> constexpr bool enum_contains(std::string_view name) {
#ifdef AFTER_HOURS_LITE_RUNTIME
  return enum_from_name<E>(name).has_value();
#else
  return magic_enum::enum_contains<E>(name);
#endif
}

} // namespace afterhours
