#pragma once

// Whether this TU is compiled with RTTI, on the same terms as
// AFTER_HOURS_EXCEPTIONS: the compiler flag is the switch. Nothing in the
// library branches on it, because the tokens, names, and ancestry below
// are the only path. It exists so a test can refuse to be built without
// the flag it is meant to prove.
#if defined(_MSC_VER) && !defined(__clang__)
#if defined(_CPPRTTI)
#define AFTER_HOURS_RTTI 1
#else
#define AFTER_HOURS_RTTI 0
#endif
#elif defined(__cpp_rtti)
#define AFTER_HOURS_RTTI 1
#else
#define AFTER_HOURS_RTTI 0
#endif

namespace afterhours {

// Identity for a type, without RTTI: the address of one inline variable
// per type. Inline variables have one address across the translation
// units of a program, on the same terms as the static component id in
// components::get_type_id. A shared library built with hidden visibility
// can hold its own copy of both, so neither was ever a way to pass types
// across that boundary.
using TypeToken = const void *;

template <typename T> inline constexpr char TYPE_TOKEN_ANCHOR{};

template <typename T> [[nodiscard]] constexpr TypeToken type_token() noexcept {
  return &TYPE_TOKEN_ANCHOR<T>;
}

} // namespace afterhours
