#pragma once

// Programmer errors only; recoverable input returns errors.

#include <cstdio>
#include <exception>
#include <cstdlib>
#include <string_view>
#include <utility>

// Compiler flag is switch; no config.h (mustn't pick backend). Don't mix TUs.
#if defined(_MSC_VER) && !defined(__clang__)
#if defined(_CPPUNWIND)
#define AFTER_HOURS_EXCEPTIONS 1
#else
#define AFTER_HOURS_EXCEPTIONS 0
#endif
#elif defined(__cpp_exceptions)
#define AFTER_HOURS_EXCEPTIONS 1
#else
#define AFTER_HOURS_EXCEPTIONS 0
#endif

namespace afterhours {

[[noreturn]] inline void fatal_error(std::string_view message) {
  std::fprintf(stderr, "afterhours: fatal: %.*s\n",
               static_cast<int>(message.size()), message.data());
  std::fflush(stderr);
  std::abort();
}

// Constructing E is fine without exceptions; throwing isn't.
template <typename E> [[noreturn]] inline void throw_or_fatal(const E &error) {
#if AFTER_HOURS_EXCEPTIONS
  throw error;
#else
  fatal_error(error.what());
#endif
}

// std::exception guarded; anything else propagates as before.
template <typename Fn, typename OnError>
inline auto call_catching_std_exception(Fn &&fn, OnError &&on_error)
    -> decltype(fn()) {
#if AFTER_HOURS_EXCEPTIONS
  try {
    return fn();
  } catch (const std::exception &error) {
    return on_error(error.what());
  }
#else
  (void)on_error;
  return fn();
#endif
}

} // namespace afterhours
