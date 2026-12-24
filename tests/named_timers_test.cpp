// Several timers on one entity, expiry that removes the component, and a
// trigger latch two systems can read in the same frame. Everything runs
// through a real SystemManager, because the reported bug lived in the update
// system rather than in the clock maths.
#include <afterhours/src/plugins/timer.h>

#include <cmath>
#include <cstdio>

using namespace afterhours;

static int checks = 0, failures = 0;
static void check(bool c, const char *w) {
  ++checks;
  if (!c) { ++failures; std::printf("  FAIL: %s\n", w); }
}
static bool near(float a, float b) { return std::fabs(a - b) < 0.0001f; }

struct ThrowCooldown {};
struct Module {};
struct Character {};
template <typename T> using Tagged = timer::TaggedTimer<T>;

// Two independent readers, registered after the timer systems. Before the
// latch, both saw nothing: TriggerUpdateSystem discarded test()'s answer
// after it had already reset the trigger.
struct ReaderA : System<timer::TriggerOnDt> {
  int *seen;
  explicit ReaderA(int &s) : seen(&s) {}
  void for_each_with(Entity &, timer::TriggerOnDt &t, float) override {
    if (t.fired()) ++*seen;
  }
};
struct ReaderB : System<timer::TriggerOnDt> {
  int *seen;
  explicit ReaderB(int &s) : seen(&s) {}
  void for_each_with(Entity &, timer::TriggerOnDt &t, float) override {
    if (t.fired()) ++*seen;
  }
};

int main() {
  // Tagged timers: three on one entity, different expiry policies.
  {
    EntityCollection ec;
    auto &e = ec.createEntity();
    e.addComponent<Tagged<ThrowCooldown>>(0.6f, timer::Expiry::Remove);
    e.addComponent<Tagged<Module>>(2.0f); // Keep
    e.addComponent<Tagged<Character>>(0.5f, timer::Expiry::Restart);
    ec.cleanup();
    SystemManager sm;
    timer::register_update_systems(sm);
    timer::register_tagged<ThrowCooldown>(sm);
    timer::register_tagged<Module>(sm);
    timer::register_tagged<Character>(sm);
    auto tick = [&](float dt) { sm.tick_all(ec.get_entities_for_mod(), dt); };

    check(e.has<Tagged<ThrowCooldown>>() && e.has<Tagged<Module>>() &&
              e.has<Tagged<Character>>(),
          "three tagged timers coexist on one entity");
    tick(0.5f);
    check(e.has<Tagged<ThrowCooldown>>(),
          "the cooldown still gates the catch at 0.5s");
    check(near(e.get<Tagged<Module>>().progress(), 0.25f),
          "each tag keeps its own time");
    check(e.get<Tagged<Character>>().fired() &&
              near(e.get<Tagged<Character>>().elapsed(), 0.f),
          "Restart fires and starts over, discarding overshoot");
    tick(0.1f);
    check(!e.has<Tagged<ThrowCooldown>>(),
          "expiry removed the cooldown component itself");
    check(e.has<Tagged<Module>>() && e.has<Tagged<Character>>(),
          "removing one tag left the other two alone");
    check(!e.get<Tagged<Character>>().fired(),
          "the fired latch clears on the next update");
    tick(2.0f);
    check(e.get<Tagged<Module>>().fired() && e.get<Tagged<Module>>().expired(),
          "Keep fires once and stays readable");
    tick(1.0f);
    check(!e.get<Tagged<Module>>().fired() && e.get<Tagged<Module>>().expired(),
          "Keep doesn't refire every frame");
    check(near(e.get<Tagged<Module>>().remaining(), 0.f), "remaining floors at 0");
  }

  // Named timers for names only known at runtime, updated by the plugin.
  {
    EntityCollection ec;
    auto &e = ec.createEntity();
    auto &timers = e.addComponent<timer::HasTimers>();
    timers.start("module", 1.2f);
    timers.start("cursor", 0.4f, timer::Expiry::Remove);
    timers.start("character", 0.08f, timer::Expiry::Restart);
    timers.start("state", 3.f);
    timers.get("state")->paused = true;
    ec.cleanup();
    SystemManager sm;
    timer::register_update_systems(sm);
    const auto deadline = timer::next_deadline(ec);
    check(deadline && near(*deadline, 0.08f),
          "next_deadline sees named timers and skips the paused one");
    sm.tick_all(ec.get_entities_for_mod(), 0.4f);
    check(!timers.has("cursor") && timers.timers.size() == 3,
          "an expired Remove entry drops out of the map");
    check(e.has<timer::HasTimers>(),
          "the container stays, so a held reference can't dangle");
    check(timers.fired("character") && !timers.fired("module"),
          "named firings are per entry");
    check(near(timers.get("module")->elapsed, 0.4f) &&
              near(timers.get("state")->elapsed, 0.f),
          "paused entries don't advance");
    check(timers.get("nope") == nullptr && !timers.cancel("nope"),
          "unknown names answer empty rather than inventing a timer");
    timers.start("module", 5.f);
    check(near(timers.get("module")->elapsed, 0.f),
          "starting a name again restarts it");
  }

  // HasTimer keeps its old shape and gains the removal switch.
  {
    EntityCollection ec;
    auto &gone = ec.createEntity();
    gone.addComponent<timer::HasTimer>(1.f).remove_on_expiry = true;
    auto &kept = ec.createEntity();
    kept.addComponent<timer::HasTimer>(1.f);
    auto &auto_reset = ec.createEntity();
    auto &ar = auto_reset.addComponent<timer::HasTimer>(1.f, true);
    ar.remove_on_expiry = true;
    ec.cleanup();
    SystemManager sm;
    timer::register_update_systems(sm);
    sm.tick_all(ec.get_entities_for_mod(), 0.5f);
    check(gone.has<timer::HasTimer>(), "not removed before its time");
    sm.tick_all(ec.get_entities_for_mod(), 0.6f);
    check(!gone.has<timer::HasTimer>(), "HasTimer removes itself on expiry");
    check(kept.has<timer::HasTimer>() && kept.get<timer::HasTimer>().is_ready(),
          "the default still keeps the component");
    check(auto_reset.has<timer::HasTimer>(),
          "auto_reset wins over remove_on_expiry");
  }

  // The reported bug, through the real systems in registration order.
  {
    EntityCollection ec;
    auto &e = ec.createEntity();
    e.addComponent<timer::TriggerOnDt>(1.f);
    int a = 0, b = 0;
    ec.cleanup();
    SystemManager sm;
    timer::register_update_systems(sm);
    sm.register_update_system(std::make_unique<ReaderA>(a));
    sm.register_update_system(std::make_unique<ReaderB>(b));
    sm.tick_all(ec.get_entities_for_mod(), 0.4f);
    check(a == 0 && b == 0, "nothing to read before the period");
    sm.tick_all(ec.get_entities_for_mod(), 0.7f);
    check(a == 1 && b == 1,
          "both systems read the same firing in one frame");
    check(e.get<timer::TriggerOnDt>().fire_count == 1 &&
              near(e.get<timer::TriggerOnDt>().current, 0.f),
          "the period still discards its 0.1s overshoot");
    sm.tick_all(ec.get_entities_for_mod(), 0.2f);
    check(a == 1 && b == 1, "the latch doesn't leak into the next frame");
    sm.tick_all(ec.get_entities_for_mod(), 2.5f);
    check(a == 2 && b == 2 && e.get<timer::TriggerOnDt>().fire_count == 2,
          "a 2.5s frame is one firing, as it always was");
    std::printf("  trigger: reader A %d, reader B %d, fires %d\n", a, b,
                e.get<timer::TriggerOnDt>().fire_count);
  }

  // Clock edges the systems don't reach.
  {
    timer::Clock instant(0.f, timer::Expiry::Keep);
    check(instant.update(0.f) && !instant.update(1.f),
          "a zero duration fires exactly once");
    timer::Clock negative(1.f, timer::Expiry::Keep);
    check(!negative.update(-5.f) && near(negative.elapsed, 0.f),
          "negative dt goes nowhere");
    timer::TriggerOnDt manual(1.f);
    check(!manual.test(0.5f) && manual.test(0.5f),
          "test() still works for callers who advance their own trigger");
    manual.reset_timer();
    check(!manual.fired() && near(manual.current, 0.f), "reset_timer clears the latch");
  }

  std::printf("named_timers_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}
