// logging_categories_test.cpp
// Source-location prefix, category levels, and the one line they exist
// for: "Registered singleton" at startup. Everything runs through the real
// logger into log_sink_fn, and the defaults are checked as exact strings,
// because "a game that changes nothing sees the same lines" is the whole
// compatibility promise.

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include <afterhours/src/core/entity_collection.h>
#include <afterhours/src/logging.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static std::vector<std::string> captured;
static void capture_sink(const char *level, const char *message) {
  captured.emplace_back(std::string(level) + " " + message);
}
static bool has(const std::string &needle) {
  for (const auto &l : captured)
    if (l.find(needle) != std::string::npos) return true;
  return false;
}
static int count(const std::string &needle) {
  int n = 0;
  for (const auto &l : captured)
    if (l.find(needle) != std::string::npos) n++;
  return n;
}

struct Config : BaseComponent {};
struct Audio : BaseComponent {};
struct Late : BaseComponent {};

int main() {
  log_sink_fn = &capture_sink;

  // --- Defaults: byte for byte what main printed -------------------------
  check(!log_source_location_shown(), "source location defaults off");
  check(!log_category_prefix_shown(), "category prefix defaults off");
  check(get_log_category_level(singleton_log_category) ==
            LogSeverity::LOG_INFO,
        "an unset category follows the global level");
  captured.clear();
  log_info("hello {}", 42);
  check(captured.size() == 1 && captured[0] == "[INFO] hello 42",
        "default info line is exactly '[INFO] hello 42'");
  captured.clear();
  log_in_category(LogSeverity::LOG_INFO, "audio", "mixer up {}", 2);
  check(captured.size() == 1 && captured[0] == "[INFO] mixer up 2",
        "a categorized line carries no tag by default");
  captured.clear();
  log_error("non-fatal by default {}", 1);
  check(captured.size() == 1 &&
            captured[0] == "[ERROR] non-fatal by default 1",
        "log_error returns without AFTER_HOURS_LOG_ERROR_ABORTS");
  // A caller that stored a format_string still compiles.
  std::format_string<int> stored = "stored {}";
  captured.clear();
  log_info(stored, 7);
  check(captured.size() == 1 && captured[0] == "[INFO] stored 7",
        "a stored std::format_string still logs");

  // --- Singleton chatter, the actual ask ---------------------------------
  EntityCollection coll;
  captured.clear();
  coll.add_singleton<Config>();
  check(count("Registered singleton") == 1,
        "singleton chatter is there by default");
  check(has("Registered singleton") && !has("[ecs.singleton]"),
        "and it is untagged by default");
  set_log_category_level(singleton_log_category, LogSeverity::LOG_WARN);
  captured.clear();
  coll.add_singleton<Audio>();
  check(count("Registered singleton") == 0,
        "LOG_WARN on ecs.singleton quiets the registration line");
  log_info("the game's own info line");
  check(has("the game's own info line"),
        "quieting one category doesn't silence the game's info logs");
  // Duplicate registration is a problem, not chatter, so it isn't in the
  // category and the quiet setting can't hide it.
  captured.clear();
  coll.add_singleton<Audio>();
  check(has("[ERROR] Already had registered singleton"),
        "a duplicate singleton still errors while the category is quiet");
  check(count("Registered singleton") == 0,
        "the duplicate's registration line stays quiet");
  clear_log_category_level(singleton_log_category);
  captured.clear();
  coll.add_singleton<Late>();
  check(count("Registered singleton") == 1,
        "clearing the category level brings the chatter back");

  // --- Category level replaces the global one, both directions ----------
  set_log_level(LogSeverity::LOG_WARN);
  set_log_category_level("audio", LogSeverity::LOG_TRACE);
  captured.clear();
  log_info("uncategorized info under global WARN");
  log_in_category(LogSeverity::LOG_TRACE, "audio", "audio trace");
  log_in_category(LogSeverity::LOG_INFO, "video", "video info");
  check(!has("uncategorized info"), "the global level still gates plain lines");
  check(has("[TRACE] audio trace"),
        "a lowered category debugs one subsystem under a quiet global");
  check(!has("video info"), "an unset category follows the quiet global");
  check(get_log_category_level("audio") == LogSeverity::LOG_TRACE,
        "get_log_category_level reports the category's own level");
  check(get_log_category_level("video") == LogSeverity::LOG_WARN,
        "and the global level for an unset one");
  set_log_category_level("", LogSeverity::LOG_TRACE);
  captured.clear();
  log_info("empty category is not a second global");
  check(captured.empty(), "setting a level for \"\" does nothing");
  set_log_level(LogSeverity::LOG_INFO);
  clear_log_category_level("audio");

  // --- Prefixes, separately ----------------------------------------------
  set_log_source_location(true);
  captured.clear();
  const int line = __LINE__ + 1;
  log_info("located {}", 3);
  check(captured.size() == 1 &&
            captured[0].find("logging_categories_test.cpp:" +
                             std::to_string(line) + ": located 3") !=
                std::string::npos,
        "source location names this file and the call's own line");
  check(captured[0].rfind("[INFO] ", 0) == 0,
        "the level tag still comes first");
  captured.clear();
  log_v(LogSeverity::LOG_INFO, std::string_view{"already formatted"});
  check(captured.size() == 1 && captured[0] == "[INFO] already formatted",
        "a pre-formatted line has no call site and stays bare");
  captured.clear();
  log_once_per(std::chrono::milliseconds(10000), VENDOR_LOG_WARN,
               "throttled but located");
  check(has("logging_categories_test.cpp:") &&
            has(": throttled but located"),
        "log_once_per knows its call site too");
  set_log_category_prefix(true);
  captured.clear();
  const int cat_line = __LINE__ + 1;
  log_in_category(LogSeverity::LOG_WARN, "audio", "underrun");
  check(captured.size() == 1 &&
            captured[0].find(":" + std::to_string(cat_line) +
                             ": [audio] underrun") != std::string::npos,
        "both prefixes read file:line: [category] message");
  set_log_source_location(false);
  captured.clear();
  log_in_category(LogSeverity::LOG_INFO, "audio", "tagged only");
  check(captured.size() == 1 && captured[0] == "[INFO] [audio] tagged only",
        "the category tag stands on its own");
  captured.clear();
  log_info("plain again");
  check(captured.size() == 1 && captured[0] == "[INFO] plain again",
        "uncategorized lines never grow a tag");
  set_log_category_prefix(false);

  log_sink_fn = nullptr;
  printf("logging_categories_test: %d/%d checks passed\n", checks_passed,
         checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
