#define AFTERHOURS_ENABLE_PROFILING 1
// Graphics first: end_drawing opens the present scope, and that path has to
// compile with profiling on, not only in a game that turns it on later.
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/perf_commands.h>
#include <afterhours/src/plugins/profiling.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>

using namespace afterhours;
static int run_count = 0, passed = 0;
static void check(bool c, const std::string &what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static bool near(double a, double b) { return std::abs(a - b) < 1e-9; }
static void sleep_ms(int ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

int main() {
  {
    const auto b = profiling::frame_breakdown(70, 20, 5);
    check(near(b.systems_ms, 15) && near(b.present_ms, 5) &&
              near(b.outside_ms, 50),
          "a 70ms frame with 20ms of scopes says 50ms is elsewhere");
    check(near(profiling::frame_breakdown(10, 30, 40).present_ms, 30),
          "present cannot exceed what scopes covered");
    check(profiling::frame_breakdown(10, 30, 0).outside_ms < 0,
          "a frame shorter than its scopes is shown, not clamped");
  }

  profiling::Collector collector({.sample_process = false});
  check(collector.start(), "collector starts");
  sleep_ms(3); // outside every scope
  {
    profiling::ScopedZone outer{"outer"};
    sleep_ms(2);
    {
      profiling::ScopedZone inner{"inner"};
      sleep_ms(3);
    }
  }
  {
    profiling::PresentScope present;
    sleep_ms(2);
  }
  collector.end_frame();
  collector.end_frame(10.0); // a frame with no scopes at all
  const auto snapshot = collector.snapshot();
  check(snapshot.breakdown.size() == 2, "one breakdown per frame");
  const auto &b = snapshot.breakdown[0];
  double outer_ms = 0, inner_ms = 0;
  for (const auto &sample : snapshot.systems) {
    if (sample.name == "outer") outer_ms = sample.last_frame_ms;
    if (sample.name == "inner") inner_ms = sample.last_frame_ms;
    check(sample.name != "present", "present is not a system");
  }
  // last_frame_ms is the second, empty frame; totals carry the first.
  for (const auto &sample : snapshot.systems) {
    if (sample.name == "outer") outer_ms = sample.total_ms;
    if (sample.name == "inner") inner_ms = sample.total_ms;
  }
  check(outer_ms >= 4 && inner_ms >= 2, "zones measured");
  check(b.systems_ms >= outer_ms - 0.5, "systems covers the outer scope");
  check(b.systems_ms < outer_ms + inner_ms - 1.0,
        "the nested zone is not counted twice");
  check(b.present_ms >= 1.5, "present split out");
  check(b.outside_ms >= 2.0, "the sleep before any scope is outside");
  check(near(snapshot.breakdown[1].outside_ms, 10.0),
        "a scopeless frame is all outside");
  check(snapshot.average_outside_ms > 0 && snapshot.average_present_ms > 0,
        "averages over retained frames");

  const auto one = profiling::select_frames(snapshot, 1, 1);
  check(one.breakdown.size() == 1 && near(one.average_outside_ms, 10.0),
        "select_frames slices the breakdown with the frames");

  const std::string json = testing::perf_commands::snapshot_json(snapshot);
  check(json.find("\"average_outside_ms\"") != std::string::npos &&
            json.find("\"last_breakdown\"") != std::string::npos,
        "dump_profile --json carries the split");

  collector.stop();
  std::printf("profiling_breakdown_test: %d/%d (frame %.1f systems %.1f "
              "present %.1f outside %.1f)\n",
              passed, run_count, b.frame_ms, b.systems_ms, b.present_ms,
              b.outside_ms);
  return passed == run_count ? 0 : 1;
}
