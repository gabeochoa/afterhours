#pragma once

// Checks for the lite runtime binaries. The UI harness has a framework of
// its own, but it also has fmt and the e2e commands, which is rather the
// point of these tests.

#include <cstdio>
#include <string>

#ifndef AFTER_HOURS_LITE_RUNTIME
#error "the lite runtime tests must be built with -DAFTER_HOURS_LITE_RUNTIME; see tests/Makefile"
#endif

namespace lite_test {

inline int &run_count() {
  static int count = 0;
  return count;
}

inline int &passed_count() {
  static int count = 0;
  return count;
}

inline void check(bool cond, const char *what, const char *file, int line) {
  run_count()++;
  if (cond) {
    passed_count()++;
  } else {
    std::fprintf(stderr, "  FAIL: %s (%s:%d)\n", what, file, line);
  }
}

inline void check_text(const std::string &got, const std::string &want,
                       const char *what, const char *file, int line) {
  run_count()++;
  if (got == want) {
    passed_count()++;
  } else {
    std::fprintf(stderr, "  FAIL: %s\n    got  [%s]\n    want [%s] (%s:%d)\n",
                 what, got.c_str(), want.c_str(), file, line);
  }
}

inline int finish(const char *suite) {
  std::printf("%s: %d/%d checks passed\n", suite, passed_count(), run_count());
  return passed_count() == run_count() ? 0 : 1;
}

} // namespace lite_test

#define CHECK(cond) lite_test::check((cond), #cond, __FILE__, __LINE__)
#define CHECK_TEXT(got, want)                                                  \
  lite_test::check_text((got), (want), #got, __FILE__, __LINE__)
