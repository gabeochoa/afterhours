#pragma once

// The one place that decides what a programmer error does in each profile.
//
// With exceptions, callers see the exception type they saw before this header
// existed. Without them there is no channel left for an error whose
// API returns a reference, a widget, or nothing, so the process says what
// happened and aborts. Recoverable input never comes through here: JSON and
// settings parsing, e2e scripts, snapshot/codec validation, and filesystem
// operations return their errors instead. See docs/lite-profile.md.

#include <cstdio>
#include <exception>
#include <cstdlib>
#include <string_view>
#include <utility>

// Whether this TU is compiled with C++ exceptions. The compiler flag is
// the switch (-fno-exceptions, MSVC /EHs-c-); there is no separate
// afterhours define to keep in sync with it, and this header deliberately
// does not include config.h, so asking the question cannot pick a backend
// for a TU that had not picked one yet. Do not mix exception settings
// across TUs that share inline or polymorphic types.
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

// E is a std::exception with what(). Constructing it is fine without
// exceptions; only throwing it is not.
template <typename E> [[noreturn]] inline void throw_or_fatal(const E &error) {
#if AFTER_HOURS_EXCEPTIONS
  throw error;
#else
  fatal_error(error.what());
#endif
}

// A game callback that may throw std::exception, where the caller already
// has an error to return. Without exceptions the callback simply cannot
// throw, so the guard is the call. Anything else a callback throws still
// propagates, as it did at every site this replaces.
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
