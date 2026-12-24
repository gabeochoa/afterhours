#define AFTERHOURS_ENABLE_PROFILING 1
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/plugins/gpu_profiling.h>

#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <chrono>

using namespace afterhours;
namespace gpu = afterhours::profiling::gpu;
static int run_count = 0, passed = 0;
static void check(bool c, const std::string &what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

// A GPU that finishes when the test says so, two polls after a pass ends.
struct FakeGl : gpu::QueryBackend {
  std::uint32_t next = 1, active = 0;
  std::map<std::uint32_t, int> polls_left;
  std::map<std::uint32_t, std::uint64_t> ns;
  std::uint64_t next_ns = 2000000;
  int finishes = 0, flushes = 0, destroyed = 0;
  bool supported(std::string &) override { return true; }
  std::uint32_t create() override { return next++; }
  void destroy(std::uint32_t) override { ++destroyed; }
  void flush_batch() override { ++flushes; }
  void begin(std::uint32_t q) override { active = q; }
  void end() override {
    polls_left[active] = 2;
    ns[active] = next_ns;
    active = 0;
  }
  bool ready(std::uint32_t q) override {
    if (polls_left[q] > 0) --polls_left[q];
    return polls_left[q] == 0;
  }
  std::uint64_t result_ns(std::uint32_t q) override { return ns[q]; }
  void finish() override {
    ++finishes;
    for (auto &[q, left] : polls_left) left = 0;
  }
};

int main() {
  {
    auto fake = std::make_unique<FakeGl>();
    FakeGl *gl = fake.get();
    gpu::Profiler profiler({.mode = gpu::Mode::Async, .max_pending = 2},
                           std::move(fake));
    check(profiler.start(), "fake backend starts");
    {
      auto world = profiler.pass("world");
      check(world.open, "pass opens");
      auto nested = profiler.pass("inside");
      check(!nested.open && profiler.refused_nested() == 1,
            "a nested pass is refused, not merged into its parent");
    }
    check(profiler.pending() == 1, "async does not wait");
    check(!profiler.sample("world"), "nothing reported before the GPU answers");
    profiler.end_frame();
    profiler.end_frame();
    const auto *world = profiler.sample("world");
    check(world && world->last_ms == 2.0 && world->samples == 1,
          "harvested frames later at the measured value");
    check(gl->flushes == 2, "batch flushed at both boundaries");
    check(gl->finishes == 0, "async never finishes");

    // Pending bound: two waiting, the third is dropped and counted.
    { auto p = profiler.pass("a"); }
    { auto p = profiler.pass("b"); }
    { auto p = profiler.pass("c"); check(!p.open, "over the bound is dropped"); }
    check(profiler.dropped() == 1, "and counted");

    profiler.set_mode(gpu::Mode::Sync);
    gl->next_ns = 500000;
    // Drain first so sync measures its own pass.
    while (profiler.pending()) profiler.poll();
    { auto p = profiler.pass("composite"); }
    check(gl->finishes == 1, "sync finishes after the pass");
    const auto *composite = profiler.sample("composite");
    check(composite && composite->last_ms == 0.5,
          "sync answers in the same frame");

    profiling::Collector collector({.sample_process = false});
    collector.start();
    profiler.publish(collector);
    collector.end_frame(16.0);
    bool counter = false;
    for (const auto &c : collector.snapshot().counters)
      if (c.name == "gpu.world" && c.value == 2.0) counter = true;
    check(counter, "passes publish into the CPU collector as counters");
    collector.stop();
    profiler.shutdown();
    check(gl->destroyed > 0, "queries deleted on shutdown");
  }

#if AFTERHOURS_GPU_PROFILING_GL
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 256;
  config.height = 256;
  check(graphics::init(config), "headless GL up");
  gpu::Profiler profiler;
  const bool started = profiler.start();
  check(started, "timer queries here: " + profiler.reason());
  if (started) {
    for (int frame = 0; frame < 40 && !profiler.sample("fill"); ++frame) {
      graphics::begin_frame();
      {
        auto fill = profiler.pass("fill");
        graphics::clear_background(Color{20, 20, 40, 255});
        for (int i = 0; i < 3000; ++i)
          draw_rectangle(RectangleType{float(i % 200), float(i % 180), 60, 60},
                         Color{(unsigned char)i, 100, 150, 255});
      }
      graphics::end_frame();
      profiler.end_frame();
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    const auto *fill = profiler.sample("fill");
    check(fill && fill->last_ms > 0.0, "a real pass measured above zero");
    std::printf("  real GL fill pass: %.3f ms over %llu samples\n",
                fill ? fill->average_ms() : 0.0,
                (unsigned long long)(fill ? fill->samples : 0));
    profiler.shutdown();
  }
  graphics::shutdown();
#else
  gpu::Profiler profiler;
  check(!profiler.start() && !profiler.reason().empty(),
        "unavailable here, with a reason instead of 0 ms");
#endif

  std::printf("gpu_profiling_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}
