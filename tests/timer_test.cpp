#define AFTER_HOURS_USE_NONE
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

static bool approx(float a, float b) { return std::fabs(a - b) < 1e-5f; }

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

  // --- count-up unchanged -------------------------------------------------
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

  // --- countdown ticks down to ready --------------------------------------
  {
    HasTimer t = HasTimer::make_countdown(10.f);
    check(t.countdown, "countdown flag set");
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

  // --- countdown auto_reset restores full remaining -----------------------
  {
    HasTimer t = HasTimer::make_countdown(5.f, true);
    check(t.update(5.f), "auto countdown fires at zero");
    check(approx(t.get_remaining(), 5.f), "auto countdown refills");
    check(!t.is_ready(), "auto countdown not immediately ready again");
  }

  // --- pause / reset / set_time in countdown ------------------------------
  {
    HasTimer t = HasTimer::make_countdown(8.f);
    t.pause();
    check(!t.update(2.f), "paused countdown does not tick");
    check(approx(t.get_remaining(), 8.f), "paused remaining held");
    t.resume();
    check(!t.update(2.f), "resumed countdown ticks");
    check(approx(t.get_remaining(), 6.f), "resumed remaining down");
    t.reset();
    check(approx(t.get_remaining(), 8.f), "countdown reset refills");
    t.set_time(2.f);
    check(approx(t.get_remaining(), 2.f), "countdown set_time sets remaining");
    t.add_time(1.f);
    check(approx(t.get_remaining(), 1.f), "countdown add_time subtracts");
  }

  // --- DTO round-trip: countdown + paused + auto_reset survive ------------
  {
    HasTimer t = HasTimer::make_countdown(12.f, true);
    t.pause();
    t.set_time(4.5f);
    const HasTimer::HasTimerDTO dto = t.to_dto();
    HasTimer restored = HasTimer::from_dto(dto);
    check(restored.countdown, "dto keeps countdown");
    check(restored.auto_reset, "dto keeps auto_reset");
    check(restored.paused, "dto keeps paused");
    check(approx(restored.reset_time, 12.f), "dto keeps duration");
    check(approx(restored.current_time, 4.5f), "dto keeps remaining");
    check(approx(restored.get_remaining(), 4.5f), "restored remaining read");
    check(restored.is_ready() == t.is_ready(), "restored ready matches");
  }

  // --- DTO round-trip: count-up still survives ----------------------------
  {
    HasTimer t(6.f, true);
    t.current_time = 2.25f;
    HasTimer restored = HasTimer::from_dto(t.to_dto());
    check(!restored.countdown, "dto count-up stays count-up");
    check(approx(restored.current_time, 2.25f), "dto count-up elapsed kept");
    check(approx(restored.get_remaining(), 3.75f), "restored count-up remaining");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  return 0;
}
