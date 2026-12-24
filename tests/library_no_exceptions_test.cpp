// library_no_exceptions_test.cpp
// Built with -fno-exceptions (see the Makefile line for this target). A build
// that cannot throw still needs a way to ask a library for an asset that may
// not be there, and find()/try_load() are that way; get() is not called here
// because throwing is the whole of its contract.

#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>

#include <afterhours/src/library.h>

#include <cstdio>
#include <string>

#if defined(__cpp_exceptions)
#error "this test only proves anything without exceptions"
#endif

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

struct Asset {
  std::string source;
  int value = 0;
};

struct TestLibrary : Library<Asset> {
  Asset convert_filename_to_object(const char *,
                                   const char *filename) override {
    return {filename, 3};
  }
  ah_std::expected<Asset, std::string>
  try_convert_filename_to_object(const char *name,
                                 const char *filename) override {
    if (std::string(filename) == "empty.png")
      return ah_std::unexpected(std::string("the file had no pixels"));
    return convert_filename_to_object(name, filename);
  }
  void unload(Asset) override {}
};

int main() {
  using Error = Library<Asset>::Error;
  TestLibrary lib;

  auto missing = lib.find(std::string("tree"));
  check(!missing && missing.error().kind == Error::MISSING_NAME &&
            missing.error().name == "tree",
        "a missing name comes back by name");
  auto unknown = lib.find(lib.intern("later"));
  check(!unknown && unknown.error().kind == Error::UNKNOWN_HANDLE &&
            unknown.error().name == "later",
        "an unloaded handle comes back by name");

  auto empty = lib.try_load("empty.png", "tree");
  check(!empty && empty.error().kind == Error::CONVERSION_FAILED &&
            empty.error().detail == "the file had no pixels",
        "a refused conversion comes back with its reason");
  check(lib.size() == 0, "nothing was stored for it");

  auto loaded = lib.try_load("tree.png", "tree");
  check(loaded && loaded->get().value == 3, "a good file loads");
  auto duplicate = lib.try_load("tree.png", "tree");
  check(!duplicate && duplicate.error().kind == Error::DUPLICATE_NAME,
        "a duplicate is refused");

  auto found = lib.find(lib.intern("tree"));
  check(found && found->get().source == "tree.png",
        "the handle resolves once the asset is there");
  if (found) found->get().value = 9;
  auto by_name = lib.find(std::string("tree"));
  check(by_name && by_name->get().value == 9,
        "handle and name are one entry");

  lib.load("rock.png", "rock");
  lib.load("empty.png", "boulder");
  check(lib.contains("rock") && !lib.contains("boulder"),
        "load() still works, and still stores nothing it could not convert");

  std::printf("library_no_exceptions_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures > 0 ? 1 : 0;
}
