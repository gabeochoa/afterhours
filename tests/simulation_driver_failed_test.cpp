#include <afterhours/ah.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>

using namespace afterhours;
using namespace std::chrono_literals;

static int tests_run = 0;
static int tests_passed = 0;
static void check(bool cond, const char *expr, int line) {
  tests_run++;
  if (cond)
    tests_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(expr) check((expr), #expr, __LINE__)

struct Health : BaseComponent {
  int hp = 0;
  explicit Health(int h) : hp(h) {}
};

// How long a call actually took. Only ever compared against the deadline
// the call was given, never against a duration a shared machine owes us.
template <typename Fn> static auto timed(Fn &&fn) {
  const auto start = std::chrono::steady_clock::now();
  const bool result = fn();
  return std::pair{result, std::chrono::steady_clock::now() - start};
}

int main() {
  // Unfinished deferred work blocks success, and the driver keeps ticking
  // until it drains rather than latching the moment done() first held.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    int jobs = 7;
    sim.systems.register_update_system([&](float) {
      ++ticks;
      if (jobs > 0) --jobs; // one deferred job lands per tick
    });
    sim.begin();
    CHECK(!sim.run_until([&] { return ticks >= 3; }, 5,
                         [&] { return jobs == 0; }));
    CHECK(ticks == 5 && !sim.finished() && jobs == 2);
    CHECK(sim.run_until([&] { return ticks >= 3; }, 5,
                        [&] { return jobs == 0; }));
    CHECK(ticks == 7 && sim.finished());
  }

  // Both answers have to hold at the same check. A target that passes
  // while work is outstanding isn't remembered for later.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    sim.systems.register_update_system([&](float) { ++ticks; });
    sim.begin();
    CHECK(!sim.run_until([&] { return ticks >= 3 && ticks < 5; }, 10,
                         [&] { return ticks >= 5; }));
    CHECK(ticks == 10 && !sim.finished() && sim.running());
  }

  // The drained predicate isn't asked until done() holds, so an expensive
  // readiness question doesn't run every tick.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0, asked = 0;
    sim.systems.register_update_system([&](float) { ++ticks; });
    sim.begin();
    CHECK(sim.run_until([&] { return ticks >= 4; }, 10, [&] {
      ++asked;
      return true;
    }));
    CHECK(ticks == 4 && asked == 1);
  }

  // Paused, tick-bounded: deferred work still outstanding means the
  // already-true predicate doesn't finish the run, and no ticks are spent.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    bool drained = false;
    sim.begin();
    sim.pause();
    CHECK(!sim.run_until([] { return true; }, 5, [&] { return drained; }));
    CHECK(sim.tick_count() == 0);
    CHECK(sim.state() == SimulationDriver::State::Paused);
    drained = true;
    CHECK(sim.run_until([] { return true; }, 5, [&] { return drained; }));
    CHECK(sim.finished());
  }

  // The deferred predicate reads the owned world through the binding, the
  // same as done() does.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    sim.collection().createEntity().addComponent<Health>(3);
    sim.systems.register_update_system([](float) {
      for (const auto &sp : EntityHelper::get_entities())
        if (sp && sp->has<Health>()) --sp->get<Health>().hp;
    });
    sim.begin();
    CHECK(sim.run_until([] { return true; }, 10, [] {
      for (const auto &sp : EntityHelper::get_entities())
        if (sp && sp->has<Health>()) return sp->get<Health>().hp <= 0;
      return false;
    }));
    CHECK(sim.tick_count() == 3);
  }

  // Failure mid-step stops the batch where it stands, keeps its reason,
  // and the call's own sweep still runs.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    sim.systems.register_update_system([&](float) {
      if (++ticks == 2) {
        for (const auto &sp : EntityHelper::get_entities())
          if (sp) sp->cleanup = true;
        sim.fail("recipe 412 has no ingredients");
      }
    });
    sim.collection().createEntity().addComponent<Health>(1);
    sim.begin();
    CHECK(sim.step(5) == 2);
    CHECK(sim.failed() && !sim.finished() && !sim.running());
    CHECK(sim.failure_reason() == "recipe 412 has no ingredients");
    CHECK(sim.collection().get_entities().empty());
  }

  // Failure outranks a predicate the same tick satisfied.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    sim.systems.register_update_system([&](float) {
      if (++ticks == 3) sim.fail("the pantry emptied");
    });
    sim.begin();
    CHECK(!sim.run_until([&] { return ticks >= 3; }, 10));
    CHECK(ticks == 3 && sim.failed());
    CHECK(sim.failure_reason() == "the pantry emptied");
  }

  // Terminal until reset: every state call and every driver call leaves a
  // failed driver alone, the first reason wins, and the wall bound returns
  // at once rather than waiting its timeout out.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    sim.systems.register_update_system([&](float) { ++ticks; });
    sim.begin();
    CHECK(sim.step(2) == 2);
    sim.fail("first");
    sim.fail("second");
    sim.begin();
    sim.resume();
    sim.pause();
    sim.finish();
    CHECK(sim.failed() && sim.failure_reason() == "first");
    CHECK(sim.step(3) == 0 && sim.advance(1.f) == 0);
    CHECK(!sim.run_until([] { return true; }, 5));
    const auto [result, took] =
        timed([&] { return sim.run_until_wall([] { return true; }, 5s); });
    CHECK(!result && took < 2s);
    CHECK(ticks == 2 && sim.tick_count() == 2);

    sim.reset();
    CHECK(sim.state() == SimulationDriver::State::Idle);
    CHECK(sim.failure_reason().empty() && !sim.failed());
    sim.begin();
    CHECK(sim.step(1) == 1 && ticks == 3);
  }

  // Setup can fail before begin(), which is where a replay usually finds
  // out its world won't build. An empty reason still says something, and a
  // finished run keeps its ending.
  {
    SimulationDriver sim;
    sim.fail("save won't load");
    CHECK(sim.failed() && sim.failure_reason() == "save won't load");
    sim.begin();
    CHECK(sim.step(1) == 0);
    sim.reset();
    sim.fail("");
    CHECK(sim.failure_reason() == "unspecified failure");
    sim.reset();
    sim.set_fixed_step(0.1f);
    sim.begin();
    sim.finish();
    sim.fail("too late");
    CHECK(sim.finished() && sim.failure_reason().empty());
  }

  // Failing a paused driver from outside sweeps the removals the pause had
  // frozen, as finish() does.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    sim.systems.register_update_system([&](float) {
      for (const auto &sp : EntityHelper::get_entities())
        if (sp) sp->cleanup = true;
      sim.pause();
    });
    sim.collection().createEntity().addComponent<Health>(1);
    sim.begin();
    CHECK(sim.step(3) == 1);
    CHECK(sim.collection().get_entities().size() == 1);
    sim.fail("giving up on this world");
    CHECK(sim.collection().get_entities().empty());
  }

  // A paused driver still times out on the wall clock. It spends the whole
  // timeout, runs no ticks, and comes back paused with its cleanup frozen.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    sim.systems.register_update_system([&](float) { ++ticks; });
    sim.collection().createEntity().addComponent<Health>(1);
    sim.begin();
    sim.pause();
    sim.collection().merge_entity_arrays();
    sim.collection().get_entities()[0]->cleanup = true;
    const auto [result, took] = timed(
        [&] { return sim.run_until_wall([] { return false; }, 40ms); });
    CHECK(!result);
    CHECK(took >= 40ms);
    CHECK(ticks == 0 && sim.tick_count() == 0);
    CHECK(sim.state() == SimulationDriver::State::Paused);
    CHECK(sim.collection().get_entities().size() == 1);
  }

  // Paused, but the deferred work lands: polling is what lets it finish a
  // simulation that isn't ticking. The predicate counts its own polls, so
  // there's no thread and no timing to race here.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    sim.collection().createEntity().addComponent<Health>(1);
    sim.begin();
    sim.pause();
    sim.collection().merge_entity_arrays();
    sim.collection().get_entities()[0]->cleanup = true;
    int polls = 0;
    CHECK(sim.run_until_wall([] { return true; }, 5s,
                             [&] { return ++polls >= 4; }));
    CHECK(polls == 4 && sim.tick_count() == 0);
    CHECK(sim.finished());
    // Success sweeps even though no tick ran.
    CHECK(sim.collection().get_entities().empty());
  }

  // A system pausing in the middle of a wall call doesn't end the wait.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0, polls = 0;
    sim.systems.register_update_system([&](float) {
      if (++ticks == 2) sim.pause();
    });
    sim.begin();
    CHECK(sim.run_until_wall([&] { return ticks >= 2; }, 5s,
                             [&] { return ++polls >= 3; }));
    CHECK(ticks == 2 && sim.finished());
  }

  // And if the work never lands, the timeout leaves that pause exactly as
  // step() would have, pending cleanup included.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    sim.systems.register_update_system([&](float) {
      if (++ticks > 1) return;
      for (const auto &sp : EntityHelper::get_entities())
        if (sp) sp->cleanup = true;
      sim.pause();
    });
    sim.collection().createEntity().addComponent<Health>(1);
    sim.begin();
    const auto [result, took] = timed(
        [&] { return sim.run_until_wall([] { return false; }, 40ms); });
    CHECK(!result && took >= 40ms);
    CHECK(ticks == 1);
    CHECK(sim.state() == SimulationDriver::State::Paused);
    CHECK(sim.collection().get_entities().size() == 1);
    sim.resume();
    CHECK(sim.step(1) == 1);
    CHECK(sim.collection().get_entities().empty());
  }

  // Running: the wall bound ticks until the deadline, and a timeout isn't
  // a failure or an ending.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    sim.systems.register_update_system([&](float) { ++ticks; });
    sim.begin();
    const auto [result, took] = timed(
        [&] { return sim.run_until_wall([] { return false; }, 30ms); });
    CHECK(!result && took >= 30ms);
    CHECK(ticks > 0 && sim.running() && !sim.failed());
  }
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0, jobs = 9;
    sim.systems.register_update_system([&](float) {
      ++ticks;
      if (jobs > 0) --jobs;
    });
    sim.begin();
    CHECK(sim.run_until_wall([&] { return ticks >= 4; }, 5s,
                             [&] { return jobs == 0; }));
    CHECK(ticks == 9 && sim.finished());
  }

  // Bounds that can't be spent: an unbegun driver returns at once, and a
  // zero timeout answers for a driver that's already there without ticking.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    sim.systems.register_update_system([&](float) { ++ticks; });
    const auto [idle, idle_took] =
        timed([&] { return sim.run_until_wall([] { return true; }, 5s); });
    CHECK(!idle && idle_took < 2s);
    sim.begin();
    CHECK(!sim.run_until_wall([] { return false; }, 0ms));
    CHECK(ticks == 0 && sim.running());
    CHECK(!sim.run_until_wall([] { return false; }, -5s));
    CHECK(ticks == 0);
    CHECK(sim.run_until_wall([] { return true; }, 0ms));
    CHECK(ticks == 0 && sim.finished());
  }

  // A system ending the run itself returns from the wall bound instead of
  // waiting it out, whether it finished or failed.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    sim.systems.register_update_system([&](float) { sim.finish(); });
    sim.begin();
    const auto [result, took] = timed(
        [&] { return sim.run_until_wall([] { return false; }, 5s); });
    CHECK(!result && took < 2s && sim.finished());
  }
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    sim.systems.register_update_system([&](float) {
      ++ticks;
      sim.fail("the bot walked off the map");
    });
    sim.begin();
    const auto [result, took] = timed([&] {
      return sim.run_until_wall([&] { return ticks >= 1; }, 5s);
    });
    CHECK(!result && took < 2s && sim.failed());
    CHECK(sim.failure_reason() == "the bot walked off the map");
  }

  // Driver calls from inside a system stay ignored, wall bound included,
  // and failing the driver from a system is not one of those calls.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    bool inner = true;
    sim.systems.register_update_system([&](float) {
      ++ticks;
      inner = sim.run_until_wall([] { return true; }, 5s);
      sim.reset(); // also ignored mid-call
    });
    sim.begin();
    CHECK(sim.step(2) == 2);
    CHECK(!inner && ticks == 2 && sim.tick_count() == 2);
  }

  printf("%d/%d checks passed\n", tests_passed, tests_run);
  return tests_passed == tests_run ? 0 : 1;
}
