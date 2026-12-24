// Lite settings: the header is the point. This test links no
// settings.cpp, no files.cpp, and no yyjson -- if that ever stops being
// true, the Makefile rule is where it will show up.
#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>

#include <afterhours/src/plugins/lite_settings.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

using namespace afterhours;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

int main() {
  LiteSettings settings;
  check(settings.set_double("volume", 0.75), "double set");
  check(settings.set("last-address", "192.168.1.20:7777"), "string set");
  check(settings.set_bool("tutorial.done", true), "bool set");
  check(settings.set_int("wins", 12), "int set");
  check(!settings.set("not a key", "x"), "a key the format cannot spell");
  check(!settings.set("", "x"), "an empty key");
  check(!settings.set_double("volume", std::nan("")),
        "NaN is not a setting a file can hold");
  check(settings.get("last-address") == "192.168.1.20:7777",
        "a string literal stays a string, not bool true");
  check(settings.get_int("wins") == 12, "int read");
  check(settings.get_bool("tutorial.done"), "bool read");
  check(std::fabs(settings.get_double("volume") - 0.75) < 1e-12,
        "double read");
  check(settings.get_int("missing", 7) == 7, "missing takes the default");

  settings.set("wins", "12abc");
  check(settings.get_int("wins", 7) == 7,
        "a malformed int is the default, not its prefix");
  settings.set("volume", "loud");
  check(settings.get_double("volume", 0.5) == 0.5, "same for double");
  settings.set("tutorial.done", "maybe");
  check(!settings.get_bool("tutorial.done", false), "and bool");

  // Any string round-trips, and the file stays readable.
  LiteSettings tricky;
  tricky.set("name", "  spaced  ");
  tricky.set("note", "one\ntwo\r\nthree\\four=five");
  tricky.set("empty", "");
  tricky.set("hash", "#not a comment");
  const std::string text = tricky.serialize();
  std::printf("---\n%s---\n", text.c_str());
  auto back = LiteSettings::parse(text);
  check(back && back->values() == tricky.values(),
        "spaced, multiline, backslash, equals, hash, and empty all survive");
  check(text.starts_with("empty=\n"), "sorted by key, so the file diffs");

  auto edited = LiteSettings::parse(
      "# a person was here\n\nwins=1\nwins=2\nname=Slime\r\n");
  check(edited && edited->get_int("wins") == 2 &&
            edited->get("name") == "Slime",
        "comments, blanks, CRLF, and last duplicate wins");

  std::string error;
  check(!LiteSettings::parse("wins\n", &error) &&
            error.starts_with("line 1"),
        "a line without = fails with its line number");
  check(!LiteSettings::parse("ok=1\nbad key=2\n", &error) &&
            error.starts_with("line 2"),
        "so does a bad key, naming the right line");
  check(!LiteSettings::parse("x=a\\tb\n"), "an unknown escape is not a guess");
  check(!LiteSettings::parse("x=a\\\n"), "neither is a trailing backslash");

  const auto dir =
      std::filesystem::temp_directory_path() / "afterhours-lite-settings";
  std::filesystem::remove_all(dir);
  const auto path = dir / "settings.txt";

  LiteSettings first_run;
  first_run.set_int("wins", 3);
  check(first_run.load(path) && first_run.size() == 0,
        "a missing file is a first run, not an error");

  check(tricky.save(path), "save creates the directory and writes atomically");
  LiteSettings loaded;
  check(loaded.load(path) && loaded.values() == tricky.values(),
        "and load reads it back exactly");
  bool temp_left = false;
  for (const auto &entry : std::filesystem::directory_iterator(dir))
    temp_left = temp_left || entry.path().string().find(".afh-tmp") != std::string::npos;
  check(!temp_left, "no temp file is left beside it");

  std::ofstream(path, std::ios::trunc) << "wins=1\nbroken\n";
  check(!loaded.load(path, &error), "a malformed file does not load");
  check(loaded.values() == tricky.values(),
        "and the settings in memory are untouched, not half-loaded");
  std::filesystem::remove_all(dir);

  std::printf("lite_settings_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures > 0 ? 1 : 0;
}
