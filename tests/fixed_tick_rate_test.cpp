#include "check.h"

#include <afterhours/ah.h>

#include <cstdio>

using namespace afterhours;

static int ticks = 0;
static float last_dt = 0.f;

static SystemManager counting_manager() {
  SystemManager sm;
  sm.register_fixed_update_system([](float dt) {
    ticks++;
    last_dt = dt;
  });
  return sm;
}

int main() {
  auto &entities = EntityHelper::get_entities_for_mod();

  {
    SystemManager sm = counting_manager();
    ticks = 0;
    sm.fixed_tick_all(entities, 0.1f);
    CHECK(ticks == 12);
    CHECK(last_dt == SystemManager::FIXED_TICK_RATE);
  }

  {
    SystemManager sm = counting_manager();
    sm.fixed_tick_rate = 1.f / 60.f;
    ticks = 0;
    sm.fixed_tick_all(entities, 0.1f);
    CHECK(ticks == 6);
    CHECK(last_dt == 1.f / 60.f);
  }

  {
    SystemManager sm = counting_manager();
    sm.fixed_tick_rate = 1.f / 60.f;
    sm.max_fixed_ticks = 4;
    ticks = 0;
    sm.fixed_tick_all(entities, 2.f);
    CHECK(ticks == 4);
    CHECK(sm.accumulator < sm.fixed_tick_rate);
    ticks = 0;
    sm.fixed_tick_all(entities, 1.f / 60.f);
    CHECK(ticks == 1);
  }

  return report();
}
