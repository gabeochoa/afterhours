#pragma once

// Flag is switch; library never branches, tests assert it.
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

// Inline variable address; not across hidden-visibility DSO.
using TypeToken = const void *;

template <typename T> inline constexpr char TYPE_TOKEN_ANCHOR{};

template <typename T> [[nodiscard]] constexpr TypeToken type_token() noexcept {
  return &TYPE_TOKEN_ANCHOR<T>;
}

} // namespace afterhours
