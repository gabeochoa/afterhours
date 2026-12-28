#pragma once

// Library never branches on flag.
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

// Not across hidden-visibility DSO.
using TypeToken = const void *;

template <typename T> inline constexpr char TYPE_TOKEN_ANCHOR{};

template <typename T> [[nodiscard]] constexpr TypeToken type_token() noexcept {
  return &TYPE_TOKEN_ANCHOR<T>;
}

// The dynamic_cast these tokens replace, in one place.
template <typename T, typename Base>
[[nodiscard]] T *token_cast(TypeToken token, Base *base) noexcept {
  return base && token == type_token<T>() ? static_cast<T *>(base) : nullptr;
}

}
