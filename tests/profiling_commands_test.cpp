#define AFTERHOURS_ENABLE_PROFILING 1
#include <afterhours/src/plugins/terminal/profiling_commands.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using namespace afterhours;

static int run = 0, passed = 0;
static void check(bool ok, const std::string &what) {
  ++run;
  if (ok) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main() {
  profiling::Collector collector({.sample_process = false});
  terminal::Console console;
  check(terminal::register_profiling_commands(console, collector),
        "four commands register");
  check(!terminal::register_profiling_commands(console, collector),
        "registering twice says so");
  check(!console.execute("profile_report").success,
        "a report with no frames fails, it is not a fast profile");
  check(!console.execute("profile_export /tmp/puz-nope.collapsed").success,
        "an export with no frames fails");
  check(!console.execute("profile_stop").success, "stopping nothing fails");
  check(console.execute("profile_start").success, "start");
  check(console.execute("profile_start").text == "already profiling",
        "starting twice keeps the first collection");

  volatile double sink = 0;
  for (int frame = 0; frame < 3; ++frame) {
    {
      profiling::ScopedZone zone("PuzzleRender", SystemPhase::Render);
      for (int i = 0; i < 200000; ++i) sink += i * 0.5;
    }
    {
      profiling::ScopedZone zone("PuzzleUpdate", SystemPhase::Update);
      for (int i = 0; i < 50000; ++i) sink += i * 0.25;
    }
    collector.counter("entities", "count", 42);
    collector.end_frame(16.0);
  }
  const auto report = console.execute("profile_report");
  check(report.success, "report works while recording");
  check(report.text.find("3 frames") != std::string::npos, "frames counted");
  check(report.text.find("PuzzleRender [Render]") != std::string::npos,
        "the render zone is named with its phase");
  check(report.text.find("entities = 42.000 count") != std::string::npos,
        "counters ride along");
  const auto one = console.execute("profile_report 1");
  check(one.text.find("PuzzleRender") != std::string::npos ||
            one.text.find("PuzzleUpdate") != std::string::npos,
        "a count limits the systems");
  check(one.text.find("PuzzleRender") == std::string::npos ||
            one.text.find("PuzzleUpdate") == std::string::npos,
        "to one of them");
  check(!console.execute("profile_report many").success, "a bad count fails");
  check(!console.execute("profile_export").success, "export needs a path");

  const fs::path base = fs::temp_directory_path() / "puz-profiling-commands";
  std::error_code ec;
  fs::remove_all(base, ec);
  const fs::path file = base / "deep" / "session.collapsed.tsv";
  check(console.execute("profile_export " + file.string()).success,
        "export to a caller path, parents created");
  std::stringstream buffer;
  buffer << std::ifstream(file).rdbuf();
  const std::string collapsed = buffer.str();
  check(collapsed.find("frame;Render;PuzzleRender ") != std::string::npos,
        "collapsed stacks a flamegraph viewer can read");
  check(collapsed.find("frame;Update;PuzzleUpdate ") != std::string::npos,
        "both phases");
  check(console.execute("profile_stop").text == "stopped after 3 frames",
        "stop keeps the collection");
  check(console.execute("profile_report").success, "still reportable after stop");
  check(console.execute("profile_start").success, "starting again");
  check(!console.execute("profile_report").success,
        "begins a fresh collection rather than appending to the old one");
  console.execute("profile_stop");

  profiling::Collector silent({.sample_process = false});
  terminal::Console other;
  terminal::register_profiling_commands(other, silent);
  other.execute("profile_start");
  silent.end_frame(16.0);
  check(!other.execute("profile_export " + (base / "empty.tsv").string()).success,
        "frames with no systems export nothing, and say so");
  check(!fs::exists(base / "empty.tsv"), "no empty file is left behind");

  fs::remove_all(base, ec);
  std::printf("%d/%d checks passed (sink %.0f)\n", passed, run, sink);
  return passed == run ? 0 : 1;
}
