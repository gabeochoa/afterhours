
#define AFTER_HOURS_USE_NONE
#include <afterhours/src/plugins/timer.h>

#include <afterhours/src/plugins/snapshot.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;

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

static bool approx(float a, float b) { return std::fabs(a - b) < 1e-5f; }

static bool near(float a, float b) { return std::fabs(a - b) < 1e-6f; }

int main() {
  printf("Running timer tests...\n\n");
  using HasTimer = timer::HasTimer;
  using HasCountdown = timer::HasCountdown;

  using TriggerOnDt = timer::TriggerOnDt;
  auto next_deadline = [](EntityCollection &ec) {
    return timer::next_deadline(ec);
  };

  { // no timers -> empty
    EntityCollection ec;
    ec.cleanup();
    check(!next_deadline(ec).has_value(), "no timers -> no deadline");
  }

  { // multiple timers -> earliest returned
    EntityCollection ec;
    ec.createEntity().addComponent<HasTimer>(5.f);
    ec.createEntity().addComponent<HasTimer>(2.f);
    ec.createEntity().addComponent<HasTimer>(9.f);
    ec.cleanup();
    const auto d = next_deadline(ec);
    check(d && near(*d, 2.f), "earliest of several timers returned");
  }

  { // a fired timer drops out; the next earliest takes over
    EntityCollection ec;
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
    EntityCollection ec;
    auto &t = ec.createEntity();
    t.addComponent<HasTimer>(3.f, true);
    t.get<HasTimer>().update(3.f);
    ec.cleanup();
    const auto d = next_deadline(ec);
    check(d && near(*d, 3.f), "auto-reset timer reports a full period");
  }

  { // a removed timer drops out
    EntityCollection ec;
    auto &early = ec.createEntity();
    early.addComponent<HasTimer>(1.f);
    ec.createEntity().addComponent<HasTimer>(7.f);
    early.removeComponent<HasTimer>();
    ec.cleanup();
    const auto d = next_deadline(ec);
    check(d && near(*d, 7.f), "removed timer drops out of the query");
  }

  { // a paused timer counts as nothing pending
    EntityCollection ec;
    auto &p = ec.createEntity();
    p.addComponent<HasTimer>(1.f);
    p.get<HasTimer>().pause();
    ec.cleanup();
    check(!next_deadline(ec).has_value(), "paused timer -> no deadline");
  }

  { // TriggerOnDt participates; partially elapsed triggers count down
    EntityCollection ec;
    auto &t = ec.createEntity();
    t.addComponent<TriggerOnDt>(10.f);
    ec.createEntity().addComponent<HasTimer>(6.f);
    t.get<TriggerOnDt>().current = 8.f;
    ec.cleanup();
    const auto d = next_deadline(ec);
    check(d && near(*d, 2.f), "earliest across both timer kinds returned");
  }

  { // only a fired timer left -> empty again
    EntityCollection ec;
    auto &t = ec.createEntity();
    t.addComponent<HasTimer>(1.f);
    t.get<HasTimer>().update(5.f);
    ec.cleanup();
    check(!next_deadline(ec).has_value(), "all timers fired -> no deadline");
  }

  { // countdown-only collection reports its deadline
    EntityCollection ec;
    auto &c = ec.createEntity();
    c.addComponent<HasCountdown>(4.f);
    ec.cleanup();
    const auto d = next_deadline(ec);
    check(d && near(*d, 4.f), "countdown participates in next_deadline");
  }

  { // paused and ready countdowns drop out; earliest across kinds wins
    EntityCollection ec;
    auto &p = ec.createEntity();
    p.addComponent<HasCountdown>(1.f);
    p.get<HasCountdown>().pause();
    auto &done = ec.createEntity();
    done.addComponent<HasCountdown>(9.f);
    done.get<HasCountdown>().set_remaining(0.f);
    ec.createEntity().addComponent<HasTimer>(6.f);
    auto &c = ec.createEntity();
    c.addComponent<HasCountdown>(2.f);
    ec.cleanup();
    const auto d = next_deadline(ec);
    check(d && near(*d, 2.f), "paused/ready countdowns drop out of the query");
  }

  {
    HasTimer t(10.f);
    check(!t.is_ready(), "count-up not ready at 0");
    t.update(3.f);
    check(approx(t.current_time, 3.f), "count-up accumulates");
    check(approx(t.get_remaining(), 7.f), "count-up remaining");
    check(approx(t.get_progress(), 0.3f), "count-up progress");
    check(!t.update(3.f), "count-up not fired yet");
    check(t.update(5.f), "count-up fires at reset_time");
  }

  {
    HasCountdown t(10.f);
    check(approx(t.duration, 10.f), "countdown duration set");
    check(approx(t.get_remaining(), 10.f), "countdown starts full");
    check(!t.is_ready(), "countdown not ready at start");
    check(!t.update(3.f), "countdown no fire early");
    check(approx(t.get_remaining(), 7.f), "countdown remaining decreases");
    check(approx(t.get_progress(), 0.3f), "countdown progress advances");
    check(t.update(7.f), "countdown fires at zero");
    check(t.is_ready(), "countdown ready at zero");
    check(approx(t.get_remaining(), 0.f), "remaining clamps at zero");
    check(t.update(1.f), "countdown stays firing once expired");
  }

  {
    HasCountdown t(5.f, true);
    check(t.update(5.f), "auto countdown fires at zero");
    check(approx(t.get_remaining(), 5.f), "auto countdown refills");
    check(!t.is_ready(), "auto countdown not immediately ready again");
  }

  {
    HasCountdown t(5.f, true);
    t.set_remaining(0.f);
    check(t.is_ready(), "countdown ready at zero remaining");
    check(t.update(1.f), "ready auto countdown still reports fired");
    check(approx(t.get_remaining(), 5.f), "ready auto countdown refills");
    check(!t.is_ready(), "refilled countdown not immediately ready");
  }

  {
    HasCountdown t = HasCountdown::from_serializable(
        timer::HasCountdownSerializable{.duration = 5.f,
                                        .remaining = 0.f,
                                        .auto_reset = true,
                                        .paused = false});
    check(t.update(1.f), "restored ready auto countdown reports fired");
    check(approx(t.get_remaining(), 5.f),
          "restored ready auto countdown refills");
  }

  {
    HasTimer count_up(5.f, true);
    check(count_up.update(7.f), "count-up auto reset fires past reset_time");
    check(approx(count_up.current_time, 0.f),
          "count-up auto reset drops overshoot");
    HasCountdown t(5.f, true);
    check(t.update(7.f), "auto countdown fires past zero");
    check(approx(t.remaining, 5.f),
          "auto countdown drops overshoot like count-up");
  }

  {
    HasCountdown t(8.f);
    t.pause();
    check(!t.update(2.f), "paused countdown does not tick");
    check(approx(t.get_remaining(), 8.f), "paused remaining held");
    t.resume();
    check(!t.update(2.f), "resumed countdown ticks");
    check(approx(t.get_remaining(), 6.f), "resumed remaining down");
    t.reset();
    check(approx(t.get_remaining(), 8.f), "countdown reset refills");
    t.set_remaining(2.f);
    check(approx(t.get_remaining(), 2.f), "countdown set_remaining sets remaining");
    t.add_time(1.f);
    check(approx(t.get_remaining(), 1.f), "countdown add_time subtracts");
  }

  {
    HasCountdown t(12.f, true);
    t.pause();
    t.set_remaining(4.5f);
    const timer::HasCountdownSerializable serializable = t.to_serializable();
    check(approx(serializable.duration, 12.f), "serializable keeps duration");
    check(approx(serializable.remaining, 4.5f), "serializable keeps remaining");
    HasCountdown restored = HasCountdown::from_serializable(serializable);
    check(restored.auto_reset, "serializable keeps auto_reset");
    check(restored.paused, "serializable keeps paused");
    check(approx(restored.duration, 12.f), "restored duration kept");
    check(approx(restored.remaining, 4.5f), "restored remaining kept");
    check(approx(restored.get_remaining(), 4.5f), "restored remaining read");
    check(restored.is_ready() == t.is_ready(), "restored ready matches");
    check(approx(restored.get_progress(), t.get_progress()),
          "restored progress matches");
    check(!restored.update(1.f), "restored paused does not tick");
  }

  {
    Entity &e = EntityHelper::createEntity();
    e.addComponent<HasCountdown>(12.f, true);
    e.get<HasCountdown>().set_remaining(4.5f);
    EntityHelper::merge_entity_arrays();

    auto ents = snapshot::take_entities();
    auto comps = snapshot::take_components<HasCountdown,
                                           timer::HasCountdownSerializable>(
        [](const HasCountdown &c) { return c.to_serializable(); });
    check(comps.size() == 1, "snapshot captures the live countdown");

    auto identity_of = [](const EntityHandle &h) {
      return std::to_string(h.slot) + ":" + std::to_string(h.gen);
    };
    snapshot::CanonicalSnapshot snap = snapshot::canonicalize(ents, identity_of);
    snapshot::add_components(
        snap, comps, identity_of, "HasCountdown",
        [](const timer::HasCountdownSerializable &s) {
          return std::vector<snapshot::Field>{
              {"duration", std::to_string(s.duration)},
              {"remaining", std::to_string(s.remaining)}};
        });
    check(snap.encode().find("HasCountdown.remaining") != std::string::npos,
          "snapshot carries the countdown fields");

    Entity &fresh = EntityHelper::createEntity();
    const HasCountdown restored =
        HasCountdown::from_serializable(comps[0].value);
    fresh.addComponent<HasCountdown>(restored.duration, restored.auto_reset);
    fresh.get<HasCountdown>().set_remaining(restored.remaining);
    if (restored.paused)
      fresh.get<HasCountdown>().pause();
    check(approx(fresh.get<HasCountdown>().get_remaining(), 4.5f),
          "restored entity keeps remaining");
    check(fresh.get<HasCountdown>().auto_reset, "restored entity keeps auto_reset");
    EntityHelper::delete_all_entities(true);
  }

  {
    SystemManager sm;
    timer::register_update_systems(sm);
    Entity &e = EntityHelper::createEntity();
    e.addComponent<HasTimer>(10.f);
    e.addComponent<HasCountdown>(10.f);
    EntityHelper::merge_entity_arrays();
    sm.run(3.f);
    check(approx(e.get<HasTimer>().current_time, 3.f),
          "registered timer system ticks");
    check(approx(e.get<HasCountdown>().get_remaining(), 7.f),
          "registered countdown system ticks");
    EntityHelper::delete_all_entities(true);
  }

  printf("timer_test: %d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
