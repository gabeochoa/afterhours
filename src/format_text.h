#pragma once

// The one formatter the library's own strings go through.
//
// Ordinarily this is std::format, and nothing below the switch is compiled.
// The lite runtime profile (AFTER_HOURS_LITE_RUNTIME, docs/lite-profile.md)
// and a toolchain with no <format> get a checked {} formatter instead: the
// format string is validated at compile time against the argument types, so
// a missing argument, a mixed automatic and manual index, an unknown
// presentation type, or a spec a type cannot take is a build error rather
// than a garbled log line. That checking is the point. A printf-style
// fallback would have been shorter and would have given it up.
//
// What it speaks is the subset the tree uses, plus the ordinary neighbours:
// automatic and manual indices, {{ and }}, fill and alignment, sign, # on
// integers, zero padding, width, precision, and s d c b B o x X e E f F g G
// a A p. Floats go through std::to_chars, which is what std::format's
// spelling is built on, so {} is the shortest round trip and {:.3f} rounds
// the same way in both profiles. What it refuses, at compile time, is what
// it cannot spell honestly: locale (L), debug (?), nested width or
// precision arguments, # on a float, a non-ASCII fill, and width or
// precision past 4096. Width counts bytes, not columns, so padding a
// non-ASCII label to a width is the one place the profiles can differ.
//
// A type of your own joins by specializing lite_formatter, which only exists
// in the checked profile:
//
//   template <> struct afterhours::lite_formatter<MyType> {
//     static std::string format(const MyType &value) { ... }
//   };
//
// That type takes {} and no spec, which is also what the std::formatter
// specializations in layout_types.h accept. Translation is not this: a
// translator's string is untrusted and its arguments are named, so it stays
// on fmt and outside the lite profile.

#include <version>

#ifndef AFTER_HOURS_HAS_FORMAT
#if defined(AFTER_HOURS_LITE_RUNTIME)
// Not even probed: clang writes a __has_include into the dependency file,
// and the lite audit reads that file.
#define AFTER_HOURS_HAS_FORMAT 0
#elif defined(__cpp_lib_format) && __has_include(<format>)
#define AFTER_HOURS_HAS_FORMAT 1
#else
#define AFTER_HOURS_HAS_FORMAT 0
#endif
#endif

#if defined(AFTER_HOURS_LITE_RUNTIME) || !AFTER_HOURS_HAS_FORMAT
#define AFTER_HOURS_CHECKED_FORMAT 1
#else
#define AFTER_HOURS_CHECKED_FORMAT 0
#endif

#if !AFTER_HOURS_CHECKED_FORMAT

#include <format>
#include <string>
#include <utility>

namespace afterhours {

template <typename... Args>
using format_string = std::format_string<Args...>;

template <typename... Args>
inline std::string format_text(format_string<Args...> fmt, Args &&...args) {
  return std::format(fmt, std::forward<Args>(args)...);
}

} // namespace afterhours

#else

#include <array>
#include <charconv>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace afterhours {

template <typename T> struct lite_formatter;

namespace format_detail {

// Not constexpr on purpose: reaching it while a format string is being
// checked is what makes the string a compile error, and the message is in
// the diagnostic. At runtime only a value no spelling exists for reaches it.
[[noreturn]] inline void format_error(const char *why) {
  std::fprintf(stderr, "afterhours: format error: %s\n", why);
  std::fflush(stderr);
  std::abort();
}

struct Spec {
  char fill = ' ';
  char align = 0;
  char sign = 0;
  char type = 0;
  bool alternate = false;
  bool zero = false;
  int width = -1;
  int precision = -1;
};

enum class Category {
  Invalid,
  String,
  Bool,
  Char,
  Integer,
  Float,
  Pointer,
  Custom
};

template <typename T> constexpr Category category_of() {
  using U = std::remove_cvref_t<T>;
  if constexpr (std::is_same_v<U, std::string> ||
                std::is_same_v<U, std::string_view> ||
                std::is_same_v<U, const char *> || std::is_same_v<U, char *> ||
                (std::is_array_v<U> &&
                 std::is_same_v<std::remove_cv_t<std::remove_extent_t<U>>,
                                char>))
    return Category::String;
  else if constexpr (std::is_same_v<U, bool>)
    return Category::Bool;
  else if constexpr (std::is_same_v<U, char>)
    return Category::Char;
  else if constexpr (std::is_integral_v<U> && !std::is_same_v<U, wchar_t> &&
                     !std::is_same_v<U, char8_t> &&
                     !std::is_same_v<U, char16_t> &&
                     !std::is_same_v<U, char32_t>)
    return Category::Integer;
  else if constexpr (std::is_floating_point_v<U>)
    return Category::Float;
  else if constexpr (std::is_same_v<U, void *> ||
                     std::is_same_v<U, const void *> ||
                     std::is_same_v<U, std::nullptr_t>)
    return Category::Pointer;
  else if constexpr (requires(const U &value) {
                       lite_formatter<U>::format(value);
                     })
    return Category::Custom;
  else
    return Category::Invalid;
}

constexpr bool one_of(char c, std::string_view set) {
  for (char s : set)
    if (c == s)
      return true;
  return false;
}

// The spec after a colon, up to the closing brace. False is a spelling this
// formatter does not speak; the caller says so.
constexpr bool parse_spec(std::string_view text, std::size_t &at, Spec &spec) {
  const auto peek = [&](std::size_t ahead = 0) -> char {
    return at + ahead < text.size() ? text[at + ahead] : '\0';
  };
  if (one_of(peek(1), "<>^") && peek() != '{' && peek() != '}') {
    if (static_cast<unsigned char>(peek()) >= 128)
      return false; // a fill is one byte here
    spec.fill = peek();
    spec.align = peek(1);
    at += 2;
  } else if (one_of(peek(), "<>^")) {
    spec.align = peek();
    at++;
  }
  if (one_of(peek(), "+- ")) {
    spec.sign = peek();
    at++;
  }
  if (peek() == '#') {
    spec.alternate = true;
    at++;
  }
  if (peek() == '0') {
    spec.zero = true;
    at++;
  }
  const auto number = [&](int &out) {
    if (peek() < '0' || peek() > '9')
      return false;
    long value = 0;
    while (peek() >= '0' && peek() <= '9') {
      value = value * 10 + (peek() - '0');
      if (value > 4096)
        return false;
      at++;
    }
    out = static_cast<int>(value);
    return true;
  };
  if (peek() >= '0' && peek() <= '9' && !number(spec.width))
    return false;
  if (peek() == '.') {
    at++;
    if (!number(spec.precision))
      return false;
  }
  if (one_of(peek(), "sdcbBoxXeEfFgGaAp")) {
    spec.type = peek();
    at++;
  }
  return peek() == '}';
}

constexpr bool spec_fits(const Spec &spec, Category category) {
  const char type = spec.type;
  switch (category) {
  case Category::Invalid:
    return false;
  case Category::Custom:
    // {} and {:} only, as the std::formatter specializations accept.
    return !spec.align && !spec.sign && !spec.alternate && !spec.zero &&
           spec.width < 0 && spec.precision < 0 && !type;
  case Category::String:
    return (!type || type == 's') && !spec.sign && !spec.alternate &&
           !spec.zero;
  case Category::Pointer:
    return (!type || type == 'p') && !spec.sign && !spec.alternate &&
           spec.precision < 0;
  case Category::Float:
    return (!type || one_of(type, "eEfFgGaA")) && !spec.alternate;
  case Category::Bool:
    if (!type || type == 's')
      return !spec.sign && !spec.alternate && !spec.zero &&
             spec.precision < 0;
    [[fallthrough]];
  case Category::Char:
    if (category == Category::Char && (!type || type == 'c'))
      return !spec.sign && !spec.alternate && !spec.zero &&
             spec.precision < 0;
    [[fallthrough]];
  case Category::Integer:
    if (type && !one_of(type, "dcbBoxX"))
      return false;
    if (spec.precision >= 0)
      return false;
    if (type == 'c')
      return !spec.sign && !spec.alternate && !spec.zero;
    return !spec.alternate || one_of(type, "bBoxX");
  }
  return false;
}

struct Replacement {
  int index = -1; // -1 is automatic
  Spec spec;
};

// One { ... }, with `at` on the brace. Leaves `at` past the closing brace.
constexpr bool parse_replacement(std::string_view text, std::size_t &at,
                                 Replacement &out) {
  at++; // {
  if (at < text.size() && text[at] >= '0' && text[at] <= '9') {
    long value = 0;
    while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
      value = value * 10 + (text[at] - '0');
      if (value > 4096)
        return false;
      at++;
    }
    out.index = static_cast<int>(value);
  }
  if (at < text.size() && text[at] == ':') {
    at++;
    if (!parse_spec(text, at, out.spec))
      return false;
  }
  if (at >= text.size() || text[at] != '}')
    return false;
  at++;
  return true;
}

template <typename... Args> constexpr void validate(std::string_view text) {
  constexpr std::array<Category, sizeof...(Args)> categories{
      category_of<Args>()...};
  for (Category category : categories)
    if (category == Category::Invalid)
      format_error("an argument has no lite_formatter and is not a string, "
                   "number, bool, char, or pointer");
  std::size_t at = 0;
  std::size_t automatic = 0;
  bool saw_automatic = false;
  bool saw_manual = false;
  while (at < text.size()) {
    if (text[at] == '}') {
      if (at + 1 >= text.size() || text[at + 1] != '}')
        format_error("a single } in a format string");
      at += 2;
      continue;
    }
    if (text[at] != '{') {
      at++;
      continue;
    }
    if (at + 1 < text.size() && text[at + 1] == '{') {
      at += 2;
      continue;
    }
    Replacement replacement;
    if (!parse_replacement(text, at, replacement))
      format_error("a replacement field this formatter does not speak "
                   "(locale, debug, nested width, or a bad spec)");
    std::size_t index = 0;
    if (replacement.index < 0) {
      saw_automatic = true;
      index = automatic++;
    } else {
      saw_manual = true;
      index = static_cast<std::size_t>(replacement.index);
    }
    if (saw_automatic && saw_manual)
      format_error("automatic and manual argument indexes in one string");
    if (index >= categories.size())
      format_error("a replacement field with no argument behind it");
    if (!spec_fits(replacement.spec, categories[index]))
      format_error("a format spec the argument type cannot take");
  }
}

inline std::string pad(const Spec &spec, std::string text, char default_align,
                       int zero_at = -1) {
  if (spec.width < 0 || text.size() >= static_cast<std::size_t>(spec.width))
    return text;
  const std::size_t missing =
      static_cast<std::size_t>(spec.width) - text.size();
  if (spec.zero && !spec.align && zero_at >= 0)
    return text.substr(0, static_cast<std::size_t>(zero_at)) +
           std::string(missing, '0') +
           text.substr(static_cast<std::size_t>(zero_at));
  const char align = spec.align ? spec.align : default_align;
  if (align == '<')
    return text + std::string(missing, spec.fill);
  if (align == '^')
    return std::string(missing / 2, spec.fill) + text +
           std::string(missing - missing / 2, spec.fill);
  return std::string(missing, spec.fill) + text;
}

inline std::string signed_text(const Spec &spec, bool negative,
                               std::string prefix, std::string digits,
                               bool zero_paddable = true) {
  std::string head = negative ? "-" : spec.sign == '+'   ? "+"
                                       : spec.sign == ' ' ? " "
                                                          : "";
  head += prefix;
  const int zero_at = zero_paddable ? static_cast<int>(head.size()) : -1;
  return pad(spec, head + digits, '>', zero_at);
}

template <typename T> std::string integer_text(T value, const Spec &spec) {
  if (spec.type == 'c') {
    if constexpr (std::is_signed_v<T>) {
      if (value < 0)
        format_error("{:c} of a value no char holds");
    }
    if (static_cast<std::uint64_t>(value) > 255)
      format_error("{:c} of a value no char holds");
    return pad(spec, std::string(1, static_cast<char>(value)), '<');
  }
  const bool negative = std::is_signed_v<T> && value < 0;
  // Magnitude without negating the most negative value.
  std::uint64_t magnitude =
      negative ? static_cast<std::uint64_t>(-(value + 1)) + 1
               : static_cast<std::uint64_t>(value);
  const unsigned base = one_of(spec.type, "bB")   ? 2
                        : spec.type == 'o'        ? 8
                        : one_of(spec.type, "xX") ? 16
                                                  : 10;
  const char *alphabet = spec.type == 'X' ? "0123456789ABCDEF"
                                          : "0123456789abcdef";
  std::string digits;
  do {
    digits.push_back(alphabet[magnitude % base]);
    magnitude /= base;
  } while (magnitude);
  for (std::size_t i = 0; i < digits.size() / 2; i++)
    std::swap(digits[i], digits[digits.size() - 1 - i]);
  std::string prefix;
  if (spec.alternate && base == 16)
    prefix = spec.type == 'X' ? "0X" : "0x";
  else if (spec.alternate && base == 2)
    prefix = spec.type == 'B' ? "0B" : "0b";
  else if (spec.alternate && base == 8 && digits.front() != '0')
    prefix = "0";
  return signed_text(spec, negative, prefix, digits);
}

template <typename T> std::string float_text(T value, const Spec &spec) {
  const char type = spec.type;
  std::string buffer(512, '\0');
  std::to_chars_result result{};
  while (true) {
    char *begin = buffer.data();
    char *end = begin + buffer.size();
    if (!type && spec.precision < 0)
      result = std::to_chars(begin, end, value);
    else if (one_of(type, "aA") && spec.precision < 0)
      result = std::to_chars(begin, end, value, std::chars_format::hex);
    else {
      const std::chars_format form =
          one_of(type, "fF")   ? std::chars_format::fixed
          : one_of(type, "eE") ? std::chars_format::scientific
          : one_of(type, "aA") ? std::chars_format::hex
                               : std::chars_format::general;
      int precision = spec.precision < 0 ? 6 : spec.precision;
      if (form == std::chars_format::general && precision == 0)
        precision = 1;
      result = std::to_chars(begin, end, value, form, precision);
    }
    if (result.ec != std::errc::value_too_large)
      break;
    buffer.resize(buffer.size() * 2);
  }
  std::string digits(buffer.data(),
                     static_cast<std::size_t>(result.ptr - buffer.data()));
  if (one_of(type, "EFGA"))
    for (char &c : digits)
      if (c >= 'a' && c <= 'z')
        c = static_cast<char>(c - 'a' + 'A');
  const bool negative = digits.starts_with('-');
  if (negative)
    digits.erase(digits.begin());
  // Zero padding an infinity would spell 00000inf, which std::format does
  // not do either.
  return signed_text(spec, negative, "", digits, std::isfinite(value));
}

inline std::string string_text(std::string_view value, const Spec &spec) {
  if (spec.precision >= 0 &&
      value.size() > static_cast<std::size_t>(spec.precision))
    value = value.substr(0, static_cast<std::size_t>(spec.precision));
  return pad(spec, std::string(value), '<');
}

template <typename T>
std::string argument_text(const T &value, const Spec &spec) {
  using U = std::remove_cvref_t<T>;
  constexpr Category category = category_of<U>();
  if constexpr (category == Category::String) {
    if constexpr (std::is_array_v<U>) {
      constexpr std::size_t extent = std::extent_v<U>;
      const std::size_t size =
          extent && value[extent - 1] == '\0' ? extent - 1 : extent;
      return string_text(std::string_view(value, size), spec);
    } else if constexpr (std::is_pointer_v<U>)
      return string_text(value ? std::string_view(value) : "(null)", spec);
    else
      return string_text(std::string_view(value), spec);
  } else if constexpr (category == Category::Bool) {
    if (!spec.type || spec.type == 's')
      return pad(spec, value ? "true" : "false", '<');
    return integer_text(value ? 1 : 0, spec);
  } else if constexpr (category == Category::Char) {
    if (!spec.type || spec.type == 'c')
      return pad(spec, std::string(1, value), '<');
    return integer_text(static_cast<int>(value), spec);
  } else if constexpr (category == Category::Integer) {
    return integer_text(value, spec);
  } else if constexpr (category == Category::Float) {
    return float_text(value, spec);
  } else if constexpr (category == Category::Pointer) {
    std::uint64_t address = 0;
    if constexpr (!std::is_same_v<U, std::nullptr_t>)
      address =
          static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(value));
    Spec hex = spec;
    hex.type = 'x';
    hex.alternate = true;
    return integer_text(address, hex);
  } else if constexpr (category == Category::Custom) {
    return lite_formatter<U>::format(value);
  } else {
    format_error("an argument with no lite_formatter");
  }
}

} // namespace format_detail

template <typename... Args> struct checked_format_string {
  std::string_view text;

  template <typename T>
    requires std::convertible_to<T, std::string_view>
  consteval checked_format_string(T &&value) : text(value) {
    format_detail::validate<Args...>(text);
  }

  [[nodiscard]] constexpr std::string_view get() const { return text; }
};

template <typename... Args>
using format_string = checked_format_string<std::type_identity_t<Args>...>;

template <typename... Args>
inline std::string format_text(format_string<Args...> fmt, Args &&...args) {
  using namespace format_detail;
  // Erased to a function and a pointer per argument, so a manual index can
  // reach any of them without a std::function per call.
  const std::array<const void *, sizeof...(Args)> values{
      static_cast<const void *>(&args)...};
  const std::array<std::string (*)(const void *, const Spec &),
                   sizeof...(Args)>
      spell{[](const void *value, const Spec &spec) {
        return argument_text(
            *static_cast<const std::remove_reference_t<Args> *>(value), spec);
      }...};
  const std::string_view text = fmt.get();
  std::string out;
  out.reserve(text.size() + 16 * sizeof...(Args));
  std::size_t at = 0;
  std::size_t automatic = 0;
  while (at < text.size()) {
    const std::size_t brace = text.find_first_of("{}", at);
    if (brace == std::string_view::npos) {
      out += text.substr(at);
      break;
    }
    out += text.substr(at, brace - at);
    at = brace;
    if (text[at] == '}' || (at + 1 < text.size() && text[at + 1] == '{')) {
      out.push_back(text[at]);
      at += 2;
      continue;
    }
    Replacement replacement;
    parse_replacement(text, at, replacement); // checked when built
    const std::size_t index =
        replacement.index < 0
            ? automatic++
            : static_cast<std::size_t>(replacement.index);
    out += spell[index](values[index], replacement.spec);
  }
  return out;
}

} // namespace afterhours

#endif
