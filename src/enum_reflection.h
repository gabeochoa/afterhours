#pragma once

// magic_enum ordinarily; lite reads declared table or compile-errors.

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
template <typename E> consteval void require_table() {
  static_assert(declared<E>,
                "the lite runtime profile needs an "
                "afterhours::enum_table_for<E> table beside this enum; see "
                "src/enum_table.h");
}
} // namespace enum_detail

template <typename E> constexpr std::size_t enum_count() {
#ifdef AFTER_HOURS_LITE_RUNTIME
  enum_detail::require_table<E>();
  return std::size(enum_table_for<E>::values);
#else
  return magic_enum::enum_count<E>();
#endif
}

template <typename E>
constexpr std::optional<std::size_t> enum_index(E value) {
#ifdef AFTER_HOURS_LITE_RUNTIME
  enum_detail::require_table<E>();
  return enum_table::find_index(enum_table_for<E>::values, value);
#else
  return magic_enum::enum_index<E>(value);
#endif
}

template <typename E>
constexpr std::optional<E> enum_from_name(std::string_view name) {
#ifdef AFTER_HOURS_LITE_RUNTIME
  enum_detail::require_table<E>();
  return enum_table::from_name(enum_table_for<E>::values, name);
#else
  return magic_enum::enum_cast<E>(name);
#endif
}

template <typename E> constexpr bool enum_contains(std::string_view name) {
  return enum_from_name<E>(name).has_value();
}

} // namespace afterhours
