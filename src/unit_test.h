#pragma once

// A unit-test registry small enough to include in every test file: TEST
// cases, CHECK, a substring filter, and one line for main. It includes
// nothing from afterhours, so a pure header's test stays a pure test.
// This is the framework tests/ui_test_harness.h used to keep to itself.
// Catch2 is still vendored for benchmarks and matchers; most tests
// don't need its nineteen thousand lines in every translation unit.

#include <cmath>
#include <cstdio>
#include <exception>
#include <string>
#include <string_view>
#include <vector>

namespace afterhours {
namespace unit_test {

struct TestEntry {
  const char *name;
  void (*fn)();
};

struct TestRegistry {
  std::vector<TestEntry> tests;
  int checks_run = 0;
  int checks_passed = 0;

  void add(const char *name, void (*fn)()) { tests.push_back({name, fn}); }

  void check(bool cond, const char *expr, const char *file, int line) {
    checks_run++;
    if (cond)
      checks_passed++;
    else
      std::fprintf(stderr, "  FAIL: %s  (%s:%d)\n", expr, file, line);
  }

  int run(std::string_view suite, std::string_view filter = {},
          std::FILE *out = stdout);
};

inline TestRegistry &default_registry() {
  static TestRegistry registry;
  return registry;
}

namespace detail {
inline TestRegistry *&active_registry() {
  static TestRegistry *registry = nullptr;
  return registry;
}
} // namespace detail

inline int TestRegistry::run(std::string_view suite, std::string_view filter,
                             std::FILE *out) {
  std::vector<TestEntry> selected;
  for (const auto &test : tests)
    if (filter.empty() || std::string_view(test.name).find(filter) !=
                              std::string_view::npos)
      selected.push_back(test);
  std::fprintf(out, "=== %.*s ===\n\n", static_cast<int>(suite.size()),
               suite.data());
  if (selected.empty()) {
    std::fprintf(out, "no tests %s\n",
                 filter.empty() ? "registered" : "match the filter");
    return 2;
  }
  TestRegistry *previous = detail::active_registry();
  detail::active_registry() = this;
  for (const auto &[name, fn] : selected) {
    std::fprintf(out, "  Running: %s\n", name);
    try {
      fn();
    } catch (const std::exception &e) {
      checks_run++;
      std::fprintf(stderr, "  FAIL: %s threw: %s\n", name, e.what());
    } catch (...) {
      checks_run++;
      std::fprintf(stderr, "  FAIL: %s threw\n", name);
    }
  }
  detail::active_registry() = previous;
  std::fprintf(out, "\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_run == 0) {
    std::fprintf(out, "no checks ran\n");
    return 1;
  }
  if (checks_passed != checks_run) {
    std::fprintf(out, "FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  std::fprintf(out, "All checks passed!\n");
  return 0;
}

inline void register_test(const char *name, void (*fn)()) {
  default_registry().add(name, fn);
}
inline std::vector<TestEntry> &test_registry() {
  return default_registry().tests;
}
inline int &tests_run() { return default_registry().checks_run; }
inline int &tests_passed() { return default_registry().checks_passed; }

inline void check(bool cond, const char *expr, const char *file, int line) {
  TestRegistry *registry = detail::active_registry();
  (registry ? *registry : default_registry()).check(cond, expr, file, line);
}

inline bool approx(float a, float b, float eps = 1.5f) {
  return std::fabs(a - b) < eps;
}

inline int run_registered_tests(const char *suite) {
  return default_registry().run(suite);
}

// One optional argument: --list, or a substring only matching tests run.
inline int run_registered_tests(const char *suite, int argc, char *argv[]) {
  std::string_view filter;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg == "--list") {
      for (const auto &test : default_registry().tests)
        std::printf("%s\n", test.name);
      return default_registry().tests.empty() ? 2 : 0;
    }
    if (!filter.empty() || arg.starts_with("--")) {
      std::fprintf(stderr, "usage: %s [--list | filter]\n",
                   argc > 0 ? argv[0] : "test");
      return 2;
    }
    filter = arg;
  }
  return default_registry().run(suite, filter);
}

} // namespace unit_test
} // namespace afterhours

#ifndef TEST
#define TEST(name)                                                             \
  static void test_##name();                                                   \
  struct Register_##name {                                                     \
    Register_##name() {                                                        \
      ::afterhours::unit_test::register_test(#name, test_##name);              \
    }                                                                          \
  } register_##name##_instance;                                                \
  static void test_##name()
#endif

#ifndef CHECK
#define CHECK(expr)                                                            \
  ::afterhours::unit_test::check((expr), #expr, __FILE__, __LINE__)
#endif

#ifndef CHECK_NEAR
#define CHECK_NEAR(a, b, eps)                                                  \
  do {                                                                         \
    float _a = (a), _b = (b), _eps = (eps);                                   \
    ::afterhours::unit_test::check(                                            \
        ::afterhours::unit_test::approx(_a, _b, _eps), #a " ~= " #b,          \
        __FILE__, __LINE__);                                                   \
    if (!::afterhours::unit_test::approx(_a, _b, _eps))                       \
      std::fprintf(stderr, "        got %.4f vs %.4f (eps %.4f)\n", _a, _b,    \
                   _eps);                                                      \
  } while (0)
#endif

// Layout tolerance, 1.5px, as the UI tests have always used it. CHECK_NEAR
// says its epsilon out loud and suits everything else.
#ifndef CHECK_APPROX
#define CHECK_APPROX(a, b) CHECK_NEAR(a, b, 1.5f)
#endif

#define AFTERHOURS_UNIT_TEST_MAIN(suite)                                       \
  int main(int argc, char *argv[]) {                                           \
    return ::afterhours::unit_test::run_registered_tests(suite, argc, argv);   \
  }
