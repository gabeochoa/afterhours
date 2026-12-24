// Two matches, one thread each; docs/concurrent-worlds.md has the rules.

#include <cstdio>
#include <set>
#include <thread>
#include <vector>

#include "../../../../ah.h"

using namespace afterhours;

namespace {

struct Diner : BaseComponent {
  int patience = 100;
  int served_at = -1;
};
struct Kitchen : BaseComponent {
  int plates_per_tick = 1;
  int tick = 0;
  int served = 0;
};

struct Service : System<Diner> {
  void for_each_with(Entity &, Diner &diner, float) override {
    if (diner.served_at < 0)
      diner.patience--;
  }
};

struct MatchResult {
  int served = 0;
  int impatient = 0;
  std::set<EntityID> live_ids;
};

struct Match {
  EntityCollection world;
  SystemManager systems;
  int diners;
  int plates_per_tick;

  Match(int diners_, int plates) : diners(diners_), plates_per_tick(plates) {
    systems.register_update_system(std::make_unique<Service>());
  }

  void seat_everyone() {
    Entity &host = world.createPermanentEntity();
    host.addComponent<Kitchen>().plates_per_tick = plates_per_tick;
    world.registerSingleton<Kitchen>(host);
    for (int i = 0; i < diners; i++)
      world.createEntity().addComponent<Diner>().patience = 20 + i % 30;
    world.merge_entity_arrays();
  }

  // False when everyone was served or walked out.
  bool tick() {
    Kitchen &kitchen = *world.get_singleton_cmp<Kitchen>();
    kitchen.tick++;
    int plates = kitchen.plates_per_tick;
    for (Entity &e : EntityQuery(world).whereHasComponent<Diner>().gen()) {
      Diner &diner = e.get<Diner>();
      if (plates == 0)
        break;
      if (diner.served_at < 0 && diner.patience > 0) {
        diner.served_at = kitchen.tick;
        kitchen.served++;
        plates--;
      }
    }
    systems.run(1.f / 60.f);
    for (const auto &sp : world.get_entities())
      if (sp->has<Diner>() && sp->get<Diner>().served_at < 0 &&
          sp->get<Diner>().patience > 0)
        return true;
    return false;
  }

  MatchResult result() {
    MatchResult out;
    out.served = world.get_singleton_cmp<Kitchen>()->served;
    for (const auto &sp : world.get_entities()) {
      out.live_ids.insert(sp->id);
      if (sp->has<Diner>() && sp->get<Diner>().served_at < 0)
        out.impatient++;
    }
    return out;
  }
};

MatchResult play(Match &match, int rounds) {
  // Bind this thread to its own world first.
  EntityHelper::ScopedCollection binding(match.world);
  for (int round = 0; round < rounds; round++) {
    if (round > 0)
      match.world.reset_for_new_session();
    match.seat_everyone();
    while (match.tick()) {
    }
  }
  return match.result();
}

} // namespace

int main() {
  Match lunch_match(60, 2);
  Match dinner_match(90, 1);
  MatchResult lunch;
  MatchResult dinner;
  std::thread a([&] { lunch = play(lunch_match, 3); });
  std::thread b([&] { dinner = play(dinner_match, 1); });
  a.join();
  b.join();

  std::printf("lunch:  %d served, %d walked out\n", lunch.served,
              lunch.impatient);
  std::printf("dinner: %d served, %d walked out\n", dinner.served,
              dinner.impatient);

  Match lunch_solo(60, 2);
  Match dinner_solo(90, 1);
  const MatchResult lunch_alone = play(lunch_solo, 3);
  const MatchResult dinner_alone = play(dinner_solo, 1);
  const auto same = [](const MatchResult &a, const MatchResult &b) {
    return a.served == b.served && a.impatient == b.impatient;
  };
  if (!same(lunch, lunch_alone) || !same(dinner, dinner_alone)) {
    std::printf("FAIL: concurrent matches disagreed with sequential ones\n");
    return 1;
  }
  for (const EntityID id : lunch.live_ids) {
    if (dinner.live_ids.contains(id)) {
      std::printf("FAIL: both matches held entity id %d\n", id);
      return 1;
    }
  }
  std::printf("both matches agree with running them one at a time, and "
              "they never shared an entity id\n");
  return 0;
}
