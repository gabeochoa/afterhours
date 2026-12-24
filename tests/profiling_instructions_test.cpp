#define AFTERHOURS_ENABLE_PROFILING 1
#include <afterhours/src/plugins/e2e_testing/perf_commands.h>
#include <afterhours/src/plugins/profiling.h>

#include <chrono>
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

static volatile std::uint64_t sink;
static void work(std::uint64_t rounds) {
  std::uint64_t x = 88172645463325252ull;
  for (std::uint64_t i = 0; i < rounds; ++i) {
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
  }
  sink = x;
}

int main() {
  const auto first = profiling::instructions_retired();
  if (!first) {
    // No counter on this platform, or a virtualised Mac whose PMU reads
    // zero. Everything downstream must say unavailable, not zero.
    profiling::Collector collector({.sample_process = false});
    check(collector.start(), "collector starts without a counter");
    work(1000000);
    collector.end_frame(16.0);
    const auto snapshot = collector.snapshot();
    check(snapshot.instructions_per_frame.empty() &&
              !snapshot.average_instructions_per_frame,
          "no counts are invented");
    check(testing::perf_commands::snapshot_json(snapshot)
                  .find("\"average_instructions_per_frame\":null") !=
              std::string::npos,
          "unavailable is null in JSON, not zero");
    collector.stop();
    auto &def = profiling::default_collector();
    def.reset();
    def.start();
    def.end_frame(16.0);
    Entity entity;
    testing::PendingE2ECommand gate;
    gate.name = "expect_instructions_below";
    gate.args = {"1000000000"};
    testing::perf_commands::HandleExpectInstructionsBelowCommand{}.for_each_with(
        entity, gate, 0.f);
    check(gate.is_consumed() && !gate.succeeded() &&
              gate.error_message.find("unavailable") != std::string::npos,
          "the e2e gate refuses to pass on a counter that is not there");
    def.stop();
    std::printf("profiling_instructions_test: %d/%d (unavailable)\n", passed,
                run_count);
    return passed == run_count ? 0 : 1;
  }
  check(first && *first > 0, "the process has retired instructions");
  work(2000000);
  const auto second = profiling::instructions_retired();
  check(second && *second > *first, "work moves the counter");

  profiling::Collector collector({.sample_process = false});
  check(collector.start(), "collector starts");
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  collector.end_frame(20.0);   // waited
  work(4000000);
  collector.end_frame(16.0);   // worked
  const auto snapshot = collector.snapshot();
  check(snapshot.instructions_per_frame.size() == 2, "one count per frame");
  const auto waited = snapshot.instructions_per_frame[0];
  const auto worked = snapshot.instructions_per_frame[1];
  check(worked > 1000000, "four million rounds is millions of instructions");
  check(worked > waited * 4,
        "a sleeping frame retires almost nothing, however long it took");
  check(snapshot.average_instructions_per_frame &&
            *snapshot.average_instructions_per_frame > 0,
        "average over retained frames");
  const auto one = profiling::select_frames(snapshot, 1, 1);
  check(one.instructions_per_frame.size() == 1 &&
            one.instructions_per_frame[0] == worked,
        "select_frames slices counts with frames");
  const std::string json = testing::perf_commands::snapshot_json(snapshot);
  check(json.find("\"average_instructions_per_frame\":") != std::string::npos &&
            json.find("null") == std::string::npos,
        "JSON carries the count, not null");
  collector.stop();

  profiling::Collector quiet(
      {.sample_process = false, .sample_instructions = false});
  quiet.start();
  work(1000000);
  quiet.end_frame(16.0);
  check(quiet.snapshot().instructions_per_frame.empty(),
        "the option really turns the syscall off");
  check(testing::perf_commands::snapshot_json(quiet.snapshot())
                .find("\"average_instructions_per_frame\":null") !=
            std::string::npos,
        "unavailable is null in JSON, not zero");
  quiet.stop();

  // The e2e gate, against the default collector it reads.
  auto &def = profiling::default_collector();
  def.reset();
  check(def.start(), "default collector starts");
  work(1000000);
  def.end_frame(16.0);
  Entity entity;
  testing::PendingE2ECommand generous;
  generous.name = "expect_instructions_below";
  generous.args = {"1000000000"};
  testing::perf_commands::HandleExpectInstructionsBelowCommand{}.for_each_with(
      entity, generous, 0.f);
  check(generous.succeeded(), "a generous budget passes");
  testing::PendingE2ECommand tight;
  tight.name = "expect_instructions_below";
  tight.args = {"1000"};
  testing::perf_commands::HandleExpectInstructionsBelowCommand{}.for_each_with(
      entity, tight, 0.f);
  check(tight.is_consumed() && !tight.succeeded() &&
            tight.error_message.find("above maximum") != std::string::npos,
        "a tight budget fails naming both numbers");
  def.stop();

  std::printf("profiling_instructions_test: %d/%d (waited %llu, worked %llu)\n",
              passed, run_count, (unsigned long long)waited,
              (unsigned long long)worked);
  return passed == run_count ? 0 : 1;
}
