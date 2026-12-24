#include <afterhours/src/plugins/json.h>
#include <afterhours/src/plugins/telemetry.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace afterhours;

static int run = 0, passed = 0;
static void check(bool ok, const std::string &what) {
  ++run;
  if (ok) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static std::vector<std::string> lines(const fs::path &p) {
  std::vector<std::string> out;
  std::ifstream in(p);
  for (std::string line; std::getline(in, line);) out.push_back(line);
  return out;
}

int main() {
  const fs::path base = fs::temp_directory_path() / "puz-file-telemetry";
  std::error_code ec;
  fs::remove_all(base, ec);
  const fs::path file = base / "nested" / "session.jsonl";

  {
    FileTelemetryProvider provider(file.string());
    check(provider.send_get("http://ignored/events",
                            {{"event", "level_start"}, {"level", "3"}, {"ts", "1"}}),
          "an event writes, creating parent folders, endpoint ignored");
    check(provider.send_get("", {{"event", "quote \" and \\ and \n newline"},
                                 {"ctrl", std::string("a\x01""b")},
                                 {"utf8", "caf\xc3\xa9 \xe2\x80\x94"}}),
          "hostile strings write");
    check(lines(file).size() == 2, "flushed per event, readable before close");
  }
  const auto first = lines(file);
  check(first.size() == 2, "two lines");
  const Json a = Json::parse(first[0]);
  check(a["event"].get<std::string>() == "level_start", "line one is real JSON");
  check(a["level"].get<std::string>() == "3", "fields stay strings");
  check(first[0].find("\"event\"") < first[0].find("\"level\"") &&
            first[0].find("\"level\"") < first[0].find("\"ts\""),
        "keys are sorted");
  const Json b = Json::parse(first[1]);
  check(b["event"].get<std::string>() == "quote \" and \\ and \n newline",
        "quotes, backslashes and newlines round trip");
  check(b["ctrl"].get<std::string>() == std::string("a\x01""b"),
        "control characters round trip");
  check(b["utf8"].get<std::string>() == "caf\xc3\xa9 \xe2\x80\x94",
        "UTF-8 passes through");

  {
    FileTelemetryProvider provider(file.string());
    check(provider.send_get("", {{"event", "second_session"}}), "append writes");
  }
  check(lines(file).size() == 3, "a new session appends, it does not truncate");
  {
    FileTelemetryProvider provider(file.string(), false);
    check(provider.send_get("", {{"event", "fresh"}}), "truncate writes");
  }
  check(lines(file).size() == 1, "append=false starts over");

  {
    FileTelemetryProvider provider;
    const fs::path via_endpoint = base / "endpoint.jsonl";
    check(provider.send_get(via_endpoint.string(), {{"event", "e"}}),
          "an empty path uses the config endpoint as the file");
    check(provider.path() == via_endpoint.string(), "and says where it went");
  }
  {
    FileTelemetryProvider provider;
    check(!provider.send_get("", {{"event", "e"}}), "no path anywhere refuses");
  }
  {
    const fs::path blocked = base / "a-file" ;
    { std::ofstream out(blocked); out << "x"; }
    FileTelemetryProvider provider((blocked / "under.jsonl").string());
    check(!provider.send_get("", {{"event", "e"}}),
          "an unwritable path refuses instead of losing the event silently");
    check(!provider.send_get("", {{"event", "e"}}), "and keeps refusing");
  }
  check(FileTelemetryProvider::to_json_line({}) == "{}\n", "no fields, one object");

  fs::remove_all(base, ec);
  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
