#pragma once

// Number parsing that returns its error instead of throwing it.
//
// This is std::stoi/stof and friends taken apart, not a new grammar: the C
// strto* function underneath is the same one they call, so leading
// whitespace, a sign, hex floats ("0x1p3"), "inf"/"nan", the current C
// locale's decimal point, and where a prefix parse stops ("12abc" is 12,
// "0x" in base 16 is 0) all mean what they meant before. No conversion is
// Invalid; errno ERANGE or a value outside T is OutOfRange, which includes
// a float too small to represent normally, exactly as std::stof throws for
// 1e-40. An unsigned parse keeps strtoull's rule that "-1" wraps.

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

// What std::sto* does: parse a prefix and say how much of the text it was.
// base applies to integers only, as it does for std::stoul.
template <typename T>
inline ParsedNumber<T> parse_number_prefix(std::string_view text,
                                           int base = 10) {
  static_assert(std::is_arithmetic_v<T> && !std::is_same_v<T, bool>,
                "parse_number_prefix needs a numeric type");
  // strto* needs a terminator, and a view into a script line has none. An
  // embedded NUL stops the parse here just as it stops std::stoi.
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

// The whole text or nothing. Trailing whitespace is trailing text, which is
// what the used == size() checks this replaces already said.
template <typename T>
inline std::optional<T> parse_number(std::string_view text, int base = 10) {
  const ParsedNumber<T> parsed = parse_number_prefix<T>(text, base);
  if (!parsed.ok() || parsed.consumed != text.size())
    return std::nullopt;
  return parsed.value;
}

// For the call sites with no error channel, such as a command-line flag:
// the same exception types std::sto* threw, and a fatal error without
// exceptions. Script and file input should use the two functions above.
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
