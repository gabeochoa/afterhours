// deterministic_clock_test.cpp
// The clock drives get_time(), fixed steps, runner waits, and both RNGs,
// and it does none of that until someone asks. The centre case runs the
// same seed and the same irregular frame script twice and compares every
// tick's time, dt, and random numbers, because "deterministic" that
// nobody compared twice is a hope.

#define FMT_HEADER_ONLY
#include <afterhours/src/ecs.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/deterministic_clock.h>
#include <afterhours/src/plugins/e2e_testing/runner.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace afterhours;
namespace clock_ = deterministic_clock;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }

struct Tick {
  uint64_t count;
  double time;
  float dt;
  int engine;
  int backend;
  bool operator==(const Tick &) const = default;
};

// One replay: irregular raw frames through the accumulator, with a fixed
// system recording what it was handed and what both RNGs said.
static std::vector<Tick> replay(uint64_t seed) {
  clock_::reset();
  clock_::set_frozen(false);
  clock_::set_time_scale(1.0);
  clock_::set_seed(seed);
  SystemManager sm;
  sm.fixed_tick_rate = 0.125f;
  sm.use_deterministic_clock();
  std::vector<Tick> ticks;
  sm.register_fixed_update_system([&](float dt) {
    ticks.push_back({clock_::ticks(), graphics::get_time(), dt,
                     RandomEngine::get().get_int(0, 1000000),
                     raylib::GetRandomValue(0, 1000000)});
  });
  // A second observer, to prove systems don't advance anything.
  int observed = 0;
  sm.register_fixed_update_system([&](float) { ++observed; });
  auto &entities = EntityHelper::get_entities_for_mod();
  for (float raw : {0.125f, 0.25f, 0.f, 0.1875f, 0.0625f, 0.5f})
    sm.fixed_tick_all(entities, raw);
  check(observed == static_cast<int>(ticks.size()),
        "both fixed systems ran on every tick");
  return ticks;
}

int main() {
  std::printf("=== deterministic clock ===\n\n");

  // Nothing arms itself.
  clock_::disable();
  clock_::reset(12345.0);
  clock_::set_seed(7);
  check(graphics::get_time() != 12345.0,
        "seeding and resetting don't make get_time deterministic");
  check(graphics::get_wall_time() >= 0.0 && graphics::get_wall_time() < 12345.0,
        "wall time is real seconds since start");

  const auto first = replay(42);
  for (const auto &t : first)
    std::printf("  tick %llu  time %.3f  dt %.3f  engine %d  raylib %d\n",
                static_cast<unsigned long long>(t.count), t.time, t.dt,
                t.engine, t.backend);
  check(first.size() == 9, "1.125 raw seconds at .125 a tick is 9 ticks");
  check(clock_::ticks() == 9,
        "the clock advanced once a tick, not once a system");
  check(near(graphics::get_time(), 1.125), "get_time reads the clock");
  check(first.front().count == 1 && near(first.front().time, 0.125),
        "a system sees the clock already advanced for its tick");
  check(near(first.back().time, 1.125) && first.back().count == 9,
        "and the last tick lands on the full script");

  const auto second = replay(42);
  check(first == second,
        "same seed and script: identical times and identical RNGs");
  const auto other = replay(43);
  check(other.size() == first.size() && other[0].time == first[0].time,
        "another seed keeps the same times");
  check(other[0].engine != first[0].engine ||
            other[1].engine != first[1].engine,
        "while RandomEngine goes somewhere else");
  check(other[0].backend != first[0].backend ||
            other[1].backend != first[1].backend,
        "and raylib's RNG too, from the same one call");
  const auto high_bits = replay(42ULL + (1ULL << 40));
  check(high_bits[0].engine != first[0].engine,
        "seeds differing only in high bits don't collide");

  // Scaled dt: the accumulator counts raw time, each tick is worth more.
  {
    clock_::reset();
    clock_::set_time_scale(2.0);
    SystemManager sm;
    sm.fixed_tick_rate = 0.125f;
    sm.use_deterministic_clock();
    std::vector<float> dts;
    sm.register_fixed_update_system([&](float dt) { dts.push_back(dt); });
    sm.fixed_tick_all(EntityHelper::get_entities_for_mod(), 0.25f);
    check(dts.size() == 2 && dts[0] == 0.25f && dts[1] == 0.25f,
          "time scale 2 hands systems .25 a tick");
    check(near(clock_::seconds(), 0.5) && clock_::ticks() == 2,
          "and the clock holds what the systems were handed");

    clock_::set_frozen(true);
    sm.fixed_tick_all(EntityHelper::get_entities_for_mod(), 0.25f);
    check(dts.size() == 4 && dts[2] == 0.f && dts[3] == 0.f,
          "frozen steps still run, with dt 0");
    check(near(clock_::seconds(), 0.5) && clock_::ticks() == 4,
          "time holds while the tick count keeps counting");
    check(graphics::get_wall_time() >= 0.0,
          "wall time doesn't freeze with it");
    clock_::set_frozen(false);
    clock_::set_time_scale(1.0);
  }

  // Parallel worlds: a clock each, interleaved, no shared state.
  {
    clock_::Clock a, b;
    a.set_seed(11);
    b.set_seed(11);
    b.set_time_scale(0.5);
    SystemManager sma, smb;
    sma.fixed_tick_rate = smb.fixed_tick_rate = 0.125f;
    sma.set_sim_clock(&a);
    smb.set_sim_clock(&b);
    auto &entities = EntityHelper::get_entities_for_mod();
    sma.fixed_tick_all(entities, 0.25f);
    smb.fixed_tick_all(entities, 0.25f);
    sma.fixed_tick_all(entities, 0.125f);
    std::printf("\n  world A %.3fs over %llu ticks, world B %.3fs over %llu\n",
                a.seconds(), static_cast<unsigned long long>(a.ticks()),
                b.seconds(), static_cast<unsigned long long>(b.ticks()));
    check(near(a.seconds(), 0.375) && a.ticks() == 3, "A ran three full ticks");
    check(near(b.seconds(), 0.125) && b.ticks() == 2,
        "B ran two half-speed ones and wasn't touched by A");
    check(a.seed_for("wind") == b.seed_for("wind"),
          "the same seed names the same stream in either world");
    RNGStream wind(static_cast<std::uint32_t>(a.seed_for("wind")));
    RNGStream wind_again(static_cast<std::uint32_t>(b.seed_for("wind")));
    check(wind.get_int(0, 1000000) == wind_again.get_int(0, 1000000),
          "so an owned stream replays without a global");
    check(!clock_::Clock{}.try_seed_for("wind"),
          "an unseeded clock still says so");
  }

  // Runner waits on simulation seconds. The host passes an absurd dt
  // every tick; only the clock gets a vote.
  {
    const auto dir = std::filesystem::temp_directory_path() /
                     "afterhours-deterministic-clock-test";
    std::filesystem::create_directories(dir);
    const auto path = dir / "waits.e2e";
    std::ofstream(path) << "wait 0.25\nok\n";
    clock_::Clock clock;
    testing::E2ERunner runner;
    runner.set_sim_clock(&clock);
    runner.load_script(path.string());
    auto &coll = EntityHelper::get_default_collection();
    int dispatched_ok = 0;
    auto runner_tick = [&](const char *label) {
      runner.tick(10.f);
      coll.merge_entity_arrays();
      for (auto &e : coll.get_entities()) {
        if (!e || !e->has<testing::PendingE2ECommand>()) continue;
        auto &cmd = e->get<testing::PendingE2ECommand>();
        if (cmd.is_consumed()) continue;
        if (cmd.is("ok")) ++dispatched_ok;
        cmd.consume();
      }
      std::printf("  %-18s clock %.3f  ok dispatched %d\n", label,
                  clock.seconds(), dispatched_ok);
    };
    runner_tick("dispatch wait");
    runner_tick("clock held");
    runner_tick("clock held again");
    check(dispatched_ok == 0, "a held clock holds the wait, host dt be damned");
    clock.advance(0.125f);
    runner_tick("+.125");
    check(dispatched_ok == 0, "half the wait isn't the wait");
    clock.advance(0.125f);
    runner_tick("+.125");
    check(dispatched_ok == 0,
          "the tick that spends the last of it doesn't also dispatch");
    runner_tick("next tick");
    check(dispatched_ok == 1, "the command after the wait arrives");
    std::filesystem::remove_all(dir);
  }

  clock_::disable();
  clock_::reset();
  std::printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
