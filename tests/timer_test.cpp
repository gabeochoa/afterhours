#include <afterhours/src/plugins/timer.h>

#include <cmath>
#include <cstdio>
#include <string>

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static bool near(float a, float b) { return std::fabs(a - b) < 1e-6f; }

int main() {
  printf("Running timer tests...\n\n");

  using HasTimer = afterhours::timer::HasTimer;
  using TriggerOnDt = afterhours::timer::TriggerOnDt;
  auto next_deadline = [](afterhours::EntityCollection &ec) {
    return afterhours::timer::next_deadline(ec);
  };

  { // no timers -> empty
    afterhours::EntityCollection ec;
    ec.cleanup();
    check(!next_deadline(ec).has_value(), "no timers -> no deadline");
  }

  { // multiple timers -> earliest returned
    afterhours::EntityCollection ec;
    ec.createEntity().addComponent<HasTimer>(5.f);
    ec.createEntity().addComponent<HasTimer>(2.f);
    ec.createEntity().addComponent<HasTimer>(9.f);
    ec.cleanup();
    const auto d = next_deadline(ec);
    check(d && near(*d, 2.f), "earliest of several timers returned");
  }

  { // a fired timer drops out; the next earliest takes over
    afterhours::EntityCollection ec;
    auto &early = ec.createEntity();
    early.addComponent<HasTimer>(1.f);
    ec.createEntity().addComponent<HasTimer>(4.f);
    check(early.get<HasTimer>().update(2.f),
          "timer fires once past its reset time");
    ec.cleanup();
    const auto d = next_deadline(ec);
    check(d && near(*d, 4.f), "fired timer drops out of the query");
  }

  { // auto-reset: fired timer's next deadline is a full period out
    afterhours::EntityCollection ec;
    auto &t = ec.createEntity();
    t.addComponent<HasTimer>(3.f, true);
    t.get<HasTimer>().update(3.f);
    ec.cleanup();
    const auto d = next_deadline(ec);
    check(d && near(*d, 3.f), "auto-reset timer reports a full period");
  }

  { // a removed timer drops out
    afterhours::EntityCollection ec;
    auto &early = ec.createEntity();
    early.addComponent<HasTimer>(1.f);
    ec.createEntity().addComponent<HasTimer>(7.f);
    early.removeComponent<HasTimer>();
    ec.cleanup();
    const auto d = next_deadline(ec);
    check(d && near(*d, 7.f), "removed timer drops out of the query");
  }

  { // a paused timer counts as nothing pending
    afterhours::EntityCollection ec;
    auto &p = ec.createEntity();
    p.addComponent<HasTimer>(1.f);
    p.get<HasTimer>().pause();
    ec.cleanup();
    check(!next_deadline(ec).has_value(), "paused timer -> no deadline");
  }

  { // TriggerOnDt participates; partially elapsed triggers count down
    afterhours::EntityCollection ec;
    auto &t = ec.createEntity();
    t.addComponent<TriggerOnDt>(10.f);
    ec.createEntity().addComponent<HasTimer>(6.f);
    t.get<TriggerOnDt>().current = 8.f;
    ec.cleanup();
    const auto d = next_deadline(ec);
    check(d && near(*d, 2.f), "earliest across both timer kinds returned");
  }

  { // only a fired timer left -> empty again
    afterhours::EntityCollection ec;
    auto &t = ec.createEntity();
    t.addComponent<HasTimer>(1.f);
    t.get<HasTimer>().update(5.f);
    ec.cleanup();
    check(!next_deadline(ec).has_value(), "all timers fired -> no deadline");
  }

  { // the systems record fires a game can consume, at the right time
    afterhours::EntityCollection ec;
    auto &e = ec.createEntity();
    e.addComponent<HasTimer>(2.f, true);
    e.addComponent<TriggerOnDt>(1.5f);
    afterhours::timer::TimerUpdateSystem timer_system;
    afterhours::timer::TriggerUpdateSystem trigger_system;
    float timer_at[4] = {};
    float trigger_at[4] = {};
    int timer_fires = 0;
    int trigger_fires = 0;
    for (int frame = 1; frame <= 50; ++frame) {
      timer_system.for_each_with(e, e.get<HasTimer>(), 0.1f);
      trigger_system.for_each_with(e, e.get<TriggerOnDt>(), 0.1f);
      if (e.get<HasTimer>().consume_fires())
        timer_at[timer_fires++] = frame * 0.1f;
      if (e.get<TriggerOnDt>().consume_fires())
        trigger_at[trigger_fires++] = frame * 0.1f;
    }
    check(timer_fires == 2 && near(timer_at[0], 2.f) && near(timer_at[1], 4.f),
          "auto-reset timer fires are observable at 2s and 4s");
    check(trigger_fires == 3 && near(trigger_at[0], 1.5f) &&
              near(trigger_at[1], 3.f) && near(trigger_at[2], 4.5f),
          "trigger fires at 1.5s, 3s, 4.5s, not at 0.8s");
  }

  { // overshoot carries, in both kinds
    HasTimer t(1.f, true);
    check(t.advance(2.5f) == 2, "a 2.5s step owes two auto-reset fires");
    check(near(t.current_time, 0.5f), "and sits at the half second");
    check(t.consume_fires() == 2 && t.pending_fires() == 0,
          "consume takes them all, once");
    TriggerOnDt trigger(1.5f);
    int fires = 0;
    // Exact in binary, and zeroing the overshoot would give four.
    for (int frame = 0; frame < 12; ++frame) fires += trigger.advance(0.625f);
    check(fires == 5, "1.5s trigger in 0.625s frames fires 5 times by 7.5s");
  }

  { // manual use sees its own fire and leaves nothing pending
    TriggerOnDt trigger(1.5f);
    check(!trigger.test(1.f), "manual test before the deadline");
    check(trigger.test(0.6f), "manual test fires");
    check(trigger.pending_fires() == 0, "and does not also leave it pending");
    check(near(trigger.current, 0.1f), "manual overshoot carries too");
    HasTimer t(1.f, true);
    check(t.update(1.25f), "manual timer update fires");
    check(t.pending_fires() == 0 && near(t.current_time, 0.25f),
          "manual timer fire is not pending either");
  }

  { // once, paused, and zero
    HasTimer once(1.f);
    check(once.advance(5.f) == 1 && once.advance(5.f) == 0,
          "a timer without auto-reset fires once");
    check(once.is_ready() && once.update(0.f),
          "and still answers ready, as it always has");
    HasTimer paused(1.f, true);
    paused.pause();
    check(paused.advance(5.f) == 0 && !paused.update(5.f),
          "a paused timer neither fires nor advances");
    HasTimer zero(0.f, true);
    check(zero.advance(0.1f) == 1 && zero.advance(0.1f) == 0,
          "a zero timer fires once, not forever");
    TriggerOnDt reset(1.f);
    reset.advance(2.f);
    reset.reset_timer();
    check(reset.pending_fires() == 0 && near(reset.current, 0.f),
          "reset discards pending fires");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  return 0;
}
