// check(), CHECK() and `return report();` for the end of main.
#pragma once

#include <cstdio>
#include <source_location>
#include <string_view>

inline int checks = 0;
inline int failures = 0;

inline void check(bool ok, std::string_view what,
                  std::source_location at = std::source_location::current()) {
  ++checks;
  if (ok)
    return;
  ++failures;
  std::fprintf(stderr, "  FAIL: %.*s  (%s:%u)\n",
               static_cast<int>(what.size()), what.data(), at.file_name(),
               static_cast<unsigned>(at.line()));
}
#define CHECK(...) check(static_cast<bool>(__VA_ARGS__), #__VA_ARGS__)

inline int report() {
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
