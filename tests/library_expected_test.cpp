// library_expected_test.cpp
// Library::find and ::try_load hand the failure back with the name in it,
// while get() and load() keep the behaviour games already depend on.

#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/library.h>

#include <cstdio>
#include <stdexcept>
#include <string>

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

using Error = Library<Asset>::Error;

// A converter in the old shape, including the two ways it used to get out of
// load(): throwing, and storing the same name on its way through.
struct TestLibrary : Library<Asset> {
  int converted = 0;
  int unloaded = 0;
  Asset convert_filename_to_object(const char *name,
                                   const char *filename) override {
    ++converted;
    const std::string file(filename);
    if (file == "throw.png") throw std::runtime_error("decoder gave up");
    if (file == "throw-int.png") throw 42;
    if (file == "reentrant.png") add(name, Asset{"winner.png", 99});
    return {file, converted};
  }
  void unload(Asset) override { ++unloaded; }
};

// The shape a backend library wants, where the load returns an empty object
// and only the subclass can tell that nothing arrived.
struct CheckedLibrary : Library<Asset> {
  int unloaded = 0;
  Asset convert_filename_to_object(const char *,
                                   const char *filename) override {
    return {filename, 1};
  }
  ah_std::expected<Asset, std::string>
  try_convert_filename_to_object(const char *name,
                                 const char *filename) override {
    (void)name;
    if (std::string(filename) == "empty.png")
      return ah_std::unexpected(std::string("the file had no pixels"));
    return Asset{filename, 7};
  }
  void unload(Asset) override { ++unloaded; }
};

static void finds_by_name_and_handle() {
  TestLibrary lib;
  auto loaded = lib.try_load("tree.png", "tree");
  check(loaded.has_value(), "try_load stores a good file");
  check(loaded && loaded->get().source == "tree.png",
        "try_load hands back the stored asset");
  check(loaded && &loaded->get() == &lib.get("tree"),
        "try_load names the stored entry, not a copy");

  auto found = lib.find(std::string("tree"));
  check(found && &found->get() == &lib.get("tree"),
        "find and get name one entry");
  if (found) found->get().value = 5;
  check(lib.get("tree").value == 5,
        "a write through find is a write to the library");

  const TestLibrary &const_lib = lib;
  auto const_found = const_lib.find(std::string("tree"));
  check(const_found && const_found->get().value == 5, "const find by name");

  const auto handle = lib.intern("tree");
  auto by_handle = lib.find(handle);
  check(by_handle && &by_handle->get() == &lib.get("tree"),
        "handle find names the same entry");
  check(const_lib.find(handle).has_value(), "const find by handle");
}

static void names_what_is_missing() {
  TestLibrary lib;
  (void)lib.try_load("tree.png", "tree");

  auto missing = lib.find(std::string("rock"));
  check(!missing, "a missing name is a failure, not a throw");
  check(missing.error().kind == Error::MISSING_NAME, "missing kind");
  check(missing.error().name == "rock",
        "the failure carries the name asked for");
  check(missing.error().handle == TestLibrary::invalid_handle,
        "a name lookup invents no handle");

  const TestLibrary &const_lib = lib;
  check(!const_lib.find(std::string("rock")), "const missing name fails too");

  auto unknown = lib.find(TestLibrary::invalid_handle);
  check(!unknown && unknown.error().kind == Error::UNKNOWN_HANDLE,
        "the invalid handle is unknown");
  check(unknown.error().name.empty(),
        "a handle this library never interned has no name to report");
  check(unknown.error().handle == TestLibrary::invalid_handle,
        "the failure carries the handle");

  // intern() before anything loads is the ordinary case, and the name is
  // known even though no asset is.
  const auto later = lib.intern("later");
  auto unloaded = lib.find(later);
  check(!unloaded && unloaded.error().kind == Error::UNKNOWN_HANDLE,
        "an interned but unloaded handle fails");
  check(unloaded.error().name == "later", "and it still says which asset");
  check(unloaded.error().handle == later, "and which handle");
  check(!const_lib.find(later), "const unknown handle fails too");

  const auto tree = lib.intern("tree");
  lib.unload_all();
  auto dropped = lib.find(tree);
  check(!dropped && dropped.error().kind == Error::UNKNOWN_HANDLE,
        "unload_all drops the handle");
  check(dropped.error().name == "tree", "the dropped handle keeps its name");
}

static void reports_load_failures() {
  TestLibrary lib;
  check(lib.try_load("a.png", "a").has_value(), "first load");

  auto duplicate = lib.try_load("a_again.png", "a");
  check(!duplicate && duplicate.error().kind == Error::DUPLICATE_NAME,
        "a duplicate name is refused");
  check(duplicate.error().name == "a", "the duplicate names the asset");
  check(duplicate.error().filename == "a_again.png",
        "and the file that was skipped");
  check(lib.converted == 1, "a duplicate still is not converted");
  check(lib.get("a").source == "a.png", "the first load keeps the name");

  auto threw = lib.try_load("throw.png", "broken");
  check(!threw && threw.error().kind == Error::CONVERSION_FAILED,
        "a throwing converter is a conversion failure");
  check(threw.error().name == "broken" &&
            threw.error().filename == "throw.png",
        "the failure names the asset and the file");
  check(threw.error().detail == "decoder gave up",
        "the converter's own words survive");
  check(!lib.contains("broken"), "nothing is stored on failure");
  check(lib.try_load("fixed.png", "broken").has_value(),
        "the same name can be loaded once the file is fixed");

  auto threw_int = lib.try_load("throw-int.png", "odd");
  check(!threw_int && threw_int.error().kind == Error::CONVERSION_FAILED,
        "throwing something that is not an exception still fails cleanly");
  check(!threw_int.error().detail.empty(), "with something to read");
  check(!lib.contains("odd"), "and nothing stored");

  auto reentrant = lib.try_load("reentrant.png", "raced");
  check(!reentrant && reentrant.error().kind == Error::DUPLICATE_NAME,
        "a converter that stored the name itself loses the race");
  check(lib.get("raced").source == "winner.png", "the stored entry won");
  check(lib.unloaded == 1, "the losing copy is unloaded, not leaked");

  CheckedLibrary checked;
  auto empty = checked.try_load("empty.png", "empty");
  check(!empty && empty.error().kind == Error::CONVERSION_FAILED,
        "a converter can refuse its own empty object");
  check(empty.error().detail == "the file had no pixels",
        "and say why in its own words");
  check(checked.size() == 0, "an empty asset is not stored as success");
  auto good = checked.try_load("good.png", "good");
  check(good && good->get().value == 7,
        "the checked converter is the one try_load calls");
}

static void keeps_the_old_spellings() {
  TestLibrary lib;
  lib.load("a.png", "a");
  lib.load("a_again.png", "a");
  check(lib.size() == 1 && lib.converted == 1,
        "load() still skips a duplicate without converting it");

  bool escaped = false;
  try {
    lib.load("throw.png", "broken");
  } catch (...) {
    escaped = true;
  }
  check(!escaped, "load() logs a throwing converter instead of passing it up");
  check(!lib.contains("broken"), "and stores nothing for it");

  bool name_threw = false;
  try {
    (void)lib.get(std::string("rock"));
  } catch (const std::out_of_range &) {
    name_threw = true;
  }
  check(name_threw, "get() on a missing name still throws out_of_range");

  bool handle_threw = false;
  try {
    (void)lib.get(TestLibrary::invalid_handle);
  } catch (const std::out_of_range &) {
    handle_threw = true;
  }
  check(handle_threw, "get() on an unknown handle still throws out_of_range");

  const TestLibrary &const_lib = lib;
  bool const_threw = false;
  try {
    (void)const_lib.get(std::string("rock"));
  } catch (const std::out_of_range &) {
    const_threw = true;
  }
  check(const_threw, "const get() throws the same way");

  // add() and get_random_match() predate Failure and keep the bare Error, so
  // nothing comparing against it has to change.
  auto added = lib.add("a", Asset{"again.png", 2});
  check(!added && added.error() == Error::DUPLICATE_NAME,
        "add() still returns the bare Error");
  auto random = lib.get_random_match("nothing-here");
  check(!random && random.error() == Error::NO_MATCH,
        "get_random_match() still returns the bare Error");
}

int main() {
  finds_by_name_and_handle();
  names_what_is_missing();
  reports_load_failures();
  keeps_the_old_spellings();
  std::printf("library_expected_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures > 0 ? 1 : 0;
}
