#pragma once

// std::sto* via strto*: same grammar, ERANGE, unsigned -1 wraps.

#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>

#include "exception_policy.h"

namespace afterhours {

enum class NumberError { None, Invalid, OutOfRange };

template <typename T> struct ParsedNumber {
  std::optional<T> value;
  std::size_t consumed = 0;
  NumberError error = NumberError::Invalid;

  [[nodiscard]] bool ok() const { return value.has_value(); }
};

// Prefix + length; base integers only.
template <typename T>
inline ParsedNumber<T> parse_number_prefix(std::string_view text,
                                           int base = 10) {
  static_assert(std::is_arithmetic_v<T> && !std::is_same_v<T, bool>,
                "parse_number_prefix needs a numeric type");
  // strto* needs terminator; embedded NUL stops as std::stoi.
  const std::string owned(text);
  const char *begin = owned.c_str();
  char *end = nullptr;
  ParsedNumber<T> result;
  errno = 0;

  if constexpr (std::is_floating_point_v<T>) {
    T value;
    if constexpr (std::is_same_v<T, float>)
      value = std::strtof(begin, &end);
    else if constexpr (std::is_same_v<T, double>)
      value = std::strtod(begin, &end);
    else
      value = std::strtold(begin, &end);
    result.consumed = static_cast<std::size_t>(end - begin);
    if (end == begin)
      return result;
    if (errno == ERANGE) {
      result.error = NumberError::OutOfRange;
      return result;
    }
    result.value = value;
  } else if constexpr (std::is_signed_v<T>) {
    const long long value = std::strtoll(begin, &end, base);
    result.consumed = static_cast<std::size_t>(end - begin);
    if (end == begin)
      return result;
    if (errno == ERANGE ||
        value < static_cast<long long>((std::numeric_limits<T>::min)()) ||
        value > static_cast<long long>((std::numeric_limits<T>::max)())) {
      result.error = NumberError::OutOfRange;
      return result;
    }
    result.value = static_cast<T>(value);
  } else {
    const unsigned long long value = std::strtoull(begin, &end, base);
    result.consumed = static_cast<std::size_t>(end - begin);
    if (end == begin)
      return result;
    if (errno == ERANGE ||
        value > static_cast<unsigned long long>(
                    (std::numeric_limits<T>::max)())) {
      result.error = NumberError::OutOfRange;
      return result;
    }
    result.value = static_cast<T>(value);
  }
  result.error = NumberError::None;
  return result;
}

// Whole text; trailing whitespace is trailing text.
template <typename T>
inline std::optional<T> parse_number(std::string_view text, int base = 10) {
  const ParsedNumber<T> parsed = parse_number_prefix<T>(text, base);
  if (!parsed.ok() || parsed.consumed != text.size())
    return std::nullopt;
  return parsed.value;
}

// No error channel only; script/file use functions above.
template <typename T>
inline T require_number(std::string_view text, int base = 10) {
  const ParsedNumber<T> parsed = parse_number_prefix<T>(text, base);
  if (parsed.ok())
    return *parsed.value;
  if (parsed.error == NumberError::OutOfRange)
    throw_or_fatal(std::out_of_range("parse_number: out of range"));
  throw_or_fatal(std::invalid_argument("parse_number: no conversion"));
}

} // namespace afterhours
