#define AFTERHOURS_ENABLE_PROFILING 1
#include <afterhours/src/plugins/latency_probe.h>
#include <afterhours/src/plugins/profiling.h>
#include <afterhours/src/plugins/soak_probe.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;

static int failures = 0;
static void check(bool ok, const std::string &what) {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
  }
}
static bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

static std::vector<trend::Point> series(std::vector<double> ys) {
  std::vector<trend::Point> points;
  for (std::size_t i = 0; i < ys.size(); ++i)
    points.push_back({250.0 * static_cast<double>(i + 1), ys[i]});
  return points;
}

static void test_trend() {
  const auto flat = trend::theil_sen(series({100, 100, 100, 100, 100, 100}));
  check(flat.valid && near(flat.per_1k, 0), "a flat series has no slope");

  const auto leak = trend::theil_sen(series({0, 125, 250, 375, 500, 625}));
  check(near(leak.per_1k, 500) && near(leak.rising, 1),
        "a steady leak reads its own rate");

  // One bucket faults in a mountain and gives it back. The median of
  // pairwise slopes shouldn't care, and a two-point delta would.
  const auto spiked = trend::theil_sen(series({100, 100, 5100, 100, 100, 100}));
  check(near(spiked.per_1k, 0), "one spiked bucket doesn't move the verdict");

  const auto two = trend::theil_sen({{0, 10}, {500, 60}});
  check(two.valid && two.degraded && near(two.per_1k, 100),
        "two points is the old two-point delta, labelled");
  check(!trend::theil_sen({{0, 10}}).valid, "one point isn't flat");
  const auto dup = trend::theil_sen({{0, 0}, {0, 999}, {1000, 0}});
  check(dup.valid && std::isfinite(dup.per_1k),
        "a duplicated x can't make an infinity");
}

static void test_judge() {
  check(soak::judge("heap", "KB", series({100, 100, 100, 100, 100, 100}),
                    256.0, 0)
                .status == soak::Status::Pass,
        "flat passes");
  check(soak::judge("heap", "KB", series({100, 140, 92, 128, 98, 116, 104}),
                    256.0, 0)
                .status == soak::Status::Pass,
        "noisy flat passes");
  const auto leak =
      soak::judge("heap", "KB", series({0, 125, 250, 375, 500, 625}), 256.0, 0);
  check(leak.status == soak::Status::Fail, "leaking fails");
  // Growth that stops at the warm-up is lazy init, not a leak.
  check(soak::judge("heap", "KB", series({0, 900, 900, 900, 900, 900}), 256.0,
                    500)
                .status == soak::Status::Pass,
        "warm-up growth is excluded");
  check(soak::judge("heap", "KB", series({0, 900}), 256.0, 500).status ==
            soak::Status::Inconclusive,
        "a run inside the warm-up can't pass");
}

static void run_probe(soak::Probe &probe, double &heap, std::vector<double> buckets) {
  for (double value : buckets) {
    heap = value;
    for (int i = 0; i < 250; ++i)
      probe.end_frame();
  }
  probe.finish();
}

static void test_soak_probe() {
  soak::Options options;
  options.sample_process = false;

  double heap = 0;
  soak::Probe clean(options);
  check(clean.add_metric("heap", "KB", 256.0, [&] { return heap; }),
        "a caller metric registers");
  check(!clean.add_metric("heap", "KB", 1.0, [&] { return heap; }),
        "a duplicate metric is refused");
  run_probe(clean, heap, {100, 140, 92, 128, 98, 116, 104, 100});
  check(clean.verdict().status == soak::Status::Pass &&
            clean.verdict().exit_code() == 0,
        "a noisy flat run passes");

  soak::Probe leaking(options);
  leaking.add_metric("heap", "KB", 256.0, [&] { return heap; });
  run_probe(leaking, heap, {0, 125, 250, 375, 500, 625, 750, 875});
  const auto verdict = leaking.verdict();
  check(verdict.status == soak::Status::Fail && verdict.exit_code() == 1,
        "a leaking run fails");
  const std::string report = soak::format_verdict(verdict);
  check(report.find("[soak]   heap") != std::string::npos &&
            report.find("FAIL") != std::string::npos,
        "the report names the row a gate audit can expect");

  soak::Probe short_run(options);
  short_run.add_metric("heap", "KB", 256.0, [&] { return heap; });
  run_probe(short_run, heap, {100, 100});
  check(short_run.verdict().status == soak::Status::Inconclusive &&
            short_run.verdict().exit_code() == 2,
        "nothing measured is inconclusive, never a pass");

  soak::Probe ungated(options);
  ungated.add_metric("heap", "KB", std::nullopt, [&] { return heap; });
  run_probe(ungated, heap, {100, 100, 100, 100, 100, 100});
  check(ungated.verdict().status == soak::Status::Inconclusive,
        "report-only rows alone can't pass a run");

  // The built-in readings sample without a window.
  soak::Probe real;
  for (int i = 0; i < 500; ++i)
    real.end_frame();
  check(real.verdict().rows.size() == 2, "RSS and cpu rows exist");
}

static latency::Frame frame_with(bool extra, int small_ink = 0) {
  latency::Frame frame;
  frame.width = 40;
  frame.height = 20;
  frame.luma.assign(40 * 20, 200);
  for (int y = 0; y < 10; ++y)
    for (int x = 0; x < 10; ++x)
      frame.luma[static_cast<std::size_t>(y * 40 + x)] = 0;
  if (extra)
    for (int y = 0; y < 10; ++y)
      for (int x = 20; x < 30; ++x)
        frame.luma[static_cast<std::size_t>(y * 40 + x)] = 0;
  for (int i = 0; i < small_ink; ++i)
    frame.luma[static_cast<std::size_t>(19 * 40 + i)] = 0;
  return frame;
}

static latency::Probe armed(latency::Outcome outcome, bool present,
                            bool baseline_extra) {
  latency::Probe probe;
  check(!probe.arm("arm", outcome, "panel", present), "the watch arms");
  probe.presented(frame_with(baseline_extra), 0, 0,
                  [](const latency::Watch &) { return false; });
  check(probe.event_queued(1000) == latency::Probe::EventResult::Fired,
        "the event fires");
  probe.input_delivered();
  return probe;
}

static void test_latency() {
  {
    auto probe = armed(latency::Outcome::UIAppears, false, false);
    probe.presented(frame_with(true), 4500, 120,
                    [](const latency::Watch &) { return true; });
    const auto *watch = probe.find("arm");
    check(watch->phase == latency::Phase::Settled, "ink plus outcome settles");
    check(watch->reading && watch->reading->event_to_ink_us == 3500 &&
              watch->reading->frames == 1 && watch->reading->ink_gained == 100,
          "the reading is event to ink, in frames and microseconds");
  }
  {
    auto probe = armed(latency::Outcome::UIDisappears, true, true);
    probe.presented(frame_with(false), 2000, 0,
                    [](const latency::Watch &) { return true; });
    const auto *watch = probe.find("arm");
    check(watch->phase == latency::Phase::Settled &&
              watch->reading->ink_lost == 100,
          "disappearance needs ink lost");
  }
  {
    // Ink lands on one frame, the outcome shows up on the next with no
    // paint of its own. A baseline difference would still see the ink.
    auto probe = armed(latency::Outcome::UIAppears, false, false);
    probe.presented(frame_with(true), 2000, 0,
                    [](const latency::Watch &) { return false; });
    probe.presented(frame_with(true), 3000, 0,
                    [](const latency::Watch &) { return true; });
    const auto *watch = probe.find("arm");
    check(watch->phase != latency::Phase::Settled && !watch->reading,
          "unrelated earlier ink can't settle an outcome");
    check(latency::unresolved_reason(*watch) ==
              "the required outcome arrived with no ink of its own",
          "the refusal says why");
  }
  {
    auto probe = armed(latency::Outcome::UIAppears, false, false);
    probe.presented(frame_with(false, latency::INK_FLOOR - 1), 2000, 0,
                    [](const latency::Watch &) { return true; });
    check(!probe.find("arm")->reading, "ink under the floor doesn't count");
  }
  {
    auto probe = armed(latency::Outcome::UIDisappears, true, false);
    probe.presented(frame_with(true), 2000, 0,
                    [](const latency::Watch &) { return true; });
    check(!probe.find("arm")->reading, "ink the wrong way doesn't count");
  }
  {
    latency::Probe probe;
    check(probe.arm("a", latency::Outcome::UIAppears, "panel", true).has_value(),
          "an already-present target is refused");
    check(!probe.arm("a", latency::Outcome::UIAppears, "panel", false),
          "then it arms");
    check(probe.arm("a", latency::Outcome::UIAppears, "x", false).has_value(),
          "a duplicate label is refused");
    check(probe.event_queued(1) == latency::Probe::EventResult::Failed,
          "an event before the baseline fails the watch");
  }
  {
    latency::Probe probe;
    probe.arm("a", latency::Outcome::UIAppears, "panel", false);
    latency::Frame flat;
    flat.width = 10;
    flat.height = 10;
    flat.luma.assign(100, 200);
    probe.presented(flat, 0, 0, [](const latency::Watch &) { return false; });
    check(probe.find("a")->phase == latency::Phase::Failed,
          "a flat baseline is unreadable, not empty");
  }
  {
    latency::Probe probe;
    probe.arm("a", latency::Outcome::UIAppears, "panel", false);
    probe.presented(frame_with(false), 0, 0,
                    [](const latency::Watch &) { return false; });
    probe.presented(std::nullopt, 0, 0,
                    [](const latency::Watch &) { return false; });
    probe.event_queued(1000);
    probe.input_delivered();
    probe.presented(frame_with(true), 2000, 0,
                    [](const latency::Watch &) { return true; });
    check(probe.find("a")->phase == latency::Phase::Failed,
          "a missing previous frame can't be measured against");
  }
  {
    auto probe = armed(latency::Outcome::UIAppears, false, false);
    for (long i = 0; i <= latency::DEADLINE_FRAMES + 1; ++i)
      probe.presented(frame_with(false), 2000, 0,
                      [](const latency::Watch &) { return false; });
    check(probe.find("arm")->phase == latency::Phase::Failed,
          "the deadline ends a watch with no ink");
  }
  const auto rgba = latency::Frame::from_rgba(1, 1, nullptr, 0);
  check(!rgba.valid(), "a short RGBA buffer makes no frame");
}

static void burn() {
  volatile double sink = 0;
  for (long i = 0; i < 2000000; ++i)
    sink += static_cast<double>(i % 7);
  (void)sink;
}

static void test_thread_cpu() {
#if defined(__APPLE__) || defined(__linux__)
  check(profiling::thread_cpu_seconds().has_value(),
        "thread CPU time exists on this platform");
#endif
  if (!profiling::thread_cpu_seconds())
    return;

  const double before = *profiling::thread_cpu_seconds();
  double now = before;
  for (int i = 0; i < 200 && now - before < 0.002; ++i) {
    burn();
    now = *profiling::thread_cpu_seconds();
  }
  check(now > before, "thread CPU time advances under known work");

  profiling::Collector collector;
  check(collector.start(), "the collector starts");
  double delta = 0;
  for (int i = 0; i < 200 && delta < 0.002; ++i) {
    burn();
    delta = collector.snapshot().thread_cpu_seconds.value_or(0);
  }
  check(delta > 0, "the profiler reports a real thread CPU delta");
  collector.stop();
  const double frozen = *collector.snapshot().thread_cpu_seconds;
  burn();
  check(near(*collector.snapshot().thread_cpu_seconds, frozen),
        "work while stopped doesn't count");
  check(collector.start(), "the collector restarts");
  double more = frozen;
  for (int i = 0; i < 200 && more - frozen < 0.002; ++i) {
    burn();
    more = *collector.snapshot().thread_cpu_seconds;
  }
  check(more > frozen, "a restart accumulates instead of resetting");
  collector.reset();
  check(collector.snapshot().thread_cpu_seconds.value_or(0) < frozen,
        "reset clears the delta");
  collector.stop();

  profiling::Options options;
  options.sample_process = false;
  profiling::Collector quiet(options);
  check(quiet.start(), "an unsampled collector starts");
  check(!quiet.snapshot().thread_cpu_seconds,
        "sample_process=false leaves the reading empty");
  quiet.stop();
}

int main() {
  test_trend();
  test_judge();
  test_soak_probe();
  test_latency();
  test_thread_cpu();
  if (!failures)
    std::printf("soak_latency_probe_test PASS\n");
  return failures ? 1 : 0;
}
