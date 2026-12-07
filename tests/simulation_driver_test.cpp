#include <afterhours/ah.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using namespace afterhours;

static int tests_run = 0;
static int tests_passed = 0;
static void check(bool cond, const char *expr, int line) {
  tests_run++;
  if (cond) tests_passed++;
  else fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(expr) check((expr), #expr, __LINE__)

struct Pos : BaseComponent {
  float x = 0, y = 0;
  Pos() = default;
  Pos(float x_, float y_) : x(x_), y(y_) {}
};
struct Vel : BaseComponent {
  float x = 0, y = 0;
  Vel() = default;
  Vel(float x_, float y_) : x(x_), y(y_) {}
};
struct Health : BaseComponent {
  int hp = 0;
  Health() = default;
  explicit Health(int h) : hp(h) {}
};

struct MoveSystem : System<Pos, Vel> {
  void for_each_with(Entity &, Pos &p, Vel &v, const float dt) override {
    p.x += v.x * dt;
    p.y += v.y * dt;
  }
};

// Records every visit, decrements health, flags the entity for cleanup at
// zero. The flag goes through EntityHelper, so it only lands in the right
// world if the driver bound its collection.
struct DecaySystem : System<Health> {
  std::vector<EntityID> seen;
  void for_each_with(Entity &e, Health &h, const float) override {
    seen.push_back(e.id);
    if (--h.hp <= 0) EntityHelper::markIDForCleanup(e.id);
  }
};

// Keeps the Pos population at a cap, spawning through EntityHelper. The
// decision derives from world state alone, so a reset rerun spawns at the
// same ticks.
static std::function<void(float)> make_spawner(int cap) {
  return [cap](float) {
    int count = 0;
    for (const auto &sp : EntityHelper::get_entities())
      if (sp && sp->has<Pos>()) count++;
    if (count < cap) {
      Entity &e = EntityHelper::createEntity();
      e.addComponent<Pos>(-50.f, 0.f);
      e.addComponent<Vel>(2.f, 0.f);
    }
  };
}

static std::string snapshot(SimulationDriver &sim) {
  sim.collection().merge_entity_arrays();
  std::string out = "n=" + std::to_string(sim.collection().get_entities().size());
  for (const auto &sp : sim.collection().get_entities()) {
    if (!sp) continue;
    out += ";id=" + std::to_string(sp->id);
    if (sp->has<Pos>()) {
      const Pos &p = sp->get<Pos>();
      out += ",pos=" + std::to_string(std::llround(p.x * 2.0)) + "/" +
             std::to_string(std::llround(p.y * 2.0));
    }
    if (sp->has<Health>())
      out += ",hp=" + std::to_string(sp->get<Health>().hp);
  }
  return out;
}

static void populate(SimulationDriver &sim, int n, float vel_x) {
  for (int i = 0; i < n; ++i) {
    Entity &e = sim.collection().createEntity();
    e.addComponent<Pos>(static_cast<float>(i * 10), static_cast<float>(i));
    e.addComponent<Vel>(vel_x + static_cast<float>(i % 3), 0.5f);
    e.addComponent<Health>(200 - i * 30);
  }
}

static uint32_t run_world(int ticks, int *render_calls) {
  uint32_t x = 12345u;
  SimulationDriver sim;
  sim.set_fixed_step(1.f / 60.f);
  sim.systems.register_fixed_update_system([&](float dt) {
    CHECK(dt == 1.f / 60.f);
    x = x * 1664525u + 1013904223u;
  });
  sim.systems.register_render_system([&](float) { (*render_calls)++; });
  CHECK(sim.step(ticks) == 0);
  CHECK(!sim.finished());
  sim.begin();
  CHECK(sim.step(ticks) == ticks);
  CHECK(sim.tick_count() == static_cast<uint64_t>(ticks));
  return x;
}

static std::string run_entity_world(int ticks, int *render_calls) {
  SimulationDriver sim;
  sim.set_fixed_step(0.5f);
  sim.systems.register_fixed_update_system(std::make_unique<MoveSystem>());
  sim.systems.register_fixed_update_system(std::make_unique<DecaySystem>());
  sim.systems.register_update_system(make_spawner(8));
  sim.systems.register_render_system([&](float) { (*render_calls)++; });
  sim.reset();
  populate(sim, 5, 1.f);
  sim.begin();
  CHECK(sim.step(ticks) == ticks);
  CHECK(sim.tick_count() == static_cast<uint64_t>(ticks));
  return snapshot(sim);
}

int main() {
  int renders_a = 0, renders_b = 0;
  const uint32_t a = run_world(120, &renders_a);
  const uint32_t b = run_world(120, &renders_b);
  CHECK(a == b);
  CHECK(renders_a == 0 && renders_b == 0);

  // Entity-level determinism: identical builds stepped identically land on
  // identical ids, positions, health and spawns.
  int ent_renders_a = 0, ent_renders_b = 0;
  const std::string world_a = run_entity_world(120, &ent_renders_a);
  const std::string world_b = run_entity_world(120, &ent_renders_b);
  CHECK(world_a == world_b);
  CHECK(world_a.find("pos=") != std::string::npos);
  CHECK(ent_renders_a == 0 && ent_renders_b == 0);

  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    sim.systems.register_update_system([&](float dt) {
      CHECK(dt == 0.1f);
      ticks++;
    });
    sim.begin();
    sim.pause();
    CHECK(sim.step(3) == 0 && ticks == 0);
    sim.resume();
    CHECK(sim.advance(0.25f) == 2);
    sim.speed = 2.f;
    CHECK(sim.advance(0.25f) == 5);
    CHECK(sim.tick_count() == 7);
    CHECK(sim.elapsed() == 7 * 0.1f);
    CHECK(sim.run_until([&] { return ticks >= 10; }, 2) == false);
    CHECK(sim.tick_count() == 9 && !sim.finished());
    CHECK(sim.run_until([&] { return ticks >= 10; }, 5) == true);
    CHECK(sim.finished() && sim.step(1) == 0);
    sim.reset();
    CHECK(sim.tick_count() == 0 && sim.elapsed() == 0.f && !sim.finished());
    CHECK(sim.collection().get_entities().empty());
  }

  // Cleanup ordering matches run(): flagged on tick 1, still visited on
  // ticks 2 and 3 of the same step(3), gone when step returns.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.5f);
    auto decay = std::make_unique<DecaySystem>();
    DecaySystem *decay_ptr = decay.get();
    sim.systems.register_fixed_update_system(std::move(decay));
    Entity &e = sim.collection().createEntity();
    e.addComponent<Health>(1);
    const EntityID victim = e.id;
    sim.begin();
    CHECK(sim.step(3) == 3);
    CHECK(decay_ptr->seen.size() == 3);
    CHECK(sim.collection().get_entities().empty());
    CHECK(!sim.collection().getEntityForID(victim).has_value());
  }
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.5f);
    auto decay = std::make_unique<DecaySystem>();
    DecaySystem *decay_ptr = decay.get();
    sim.systems.register_fixed_update_system(std::move(decay));
    sim.collection().createEntity().addComponent<Health>(1);
    sim.begin();
    CHECK(sim.step(1) == 1);
    CHECK(decay_ptr->seen.size() == 1);
    CHECK(sim.collection().get_entities().empty());
  }

  // A system pausing mid-step stops the batch, and the pending cleanup
  // sweep waits for it: the flagged entity survives the pause.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.5f);
    auto decay = std::make_unique<DecaySystem>();
    DecaySystem *decay_ptr = decay.get();
    sim.systems.register_fixed_update_system(std::move(decay));
    int ticks = 0;
    sim.systems.register_update_system([&](float) {
      if (++ticks == 1) sim.pause();
    });
    Entity &e = sim.collection().createEntity();
    e.addComponent<Health>(1);
    sim.begin();
    CHECK(sim.step(3) == 1);
    CHECK(sim.state() == SimulationDriver::State::Paused);
    CHECK(sim.collection().get_entities().size() == 1);
    CHECK(sim.collection().get_entities()[0]->cleanup);
    sim.resume();
    CHECK(sim.step(2) == 2);
    // Both resumed ticks still visit the flagged entity; the sweep lands
    // when this call ends.
    CHECK(decay_ptr->seen.size() == 3);
    CHECK(sim.collection().get_entities().empty());
    CHECK(sim.tick_count() == 3);
  }

  // pause()/finish() mid-step(n) run no further ticks.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    sim.systems.register_update_system([&](float) {
      if (++ticks == 2) sim.pause();
    });
    sim.begin();
    CHECK(sim.step(5) == 2);
    CHECK(sim.tick_count() == 2 && ticks == 2);
    sim.resume();
    CHECK(sim.step(3) == 3);
    CHECK(sim.tick_count() == 5 && ticks == 5);
  }
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    sim.systems.register_update_system([&](float) {
      if (++ticks == 2) sim.finish();
    });
    sim.begin();
    CHECK(sim.step(5) == 2);
    CHECK(sim.finished() && sim.tick_count() == 2);
    CHECK(sim.step(1) == 0 && ticks == 2);
  }

  // run_until: an already-satisfied predicate succeeds while paused; an
  // unbegun driver never succeeds.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    CHECK(sim.run_until([] { return true; }, 5) == false);
    CHECK(!sim.finished());
    sim.begin();
    sim.pause();
    CHECK(sim.run_until([] { return false; }, 5) == false);
    CHECK(sim.tick_count() == 0);
    CHECK(sim.run_until([] { return true; }, 5) == true);
    CHECK(sim.finished());
  }

  // run_until predicates read the owned world through the binding, and the
  // sweep lands when the call ends: the entity flagged at tick 5 is gone
  // after run_until returns.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.5f);
    sim.systems.register_fixed_update_system(std::make_unique<DecaySystem>());
    sim.collection().createEntity().addComponent<Health>(5);
    sim.begin();
    const bool reached = sim.run_until(
        [] {
          for (const auto &sp : EntityHelper::get_entities())
            if (sp && sp->cleanup) return true;
          return false;
        },
        20);
    CHECK(reached);
    CHECK(sim.tick_count() == 5);
    CHECK(sim.collection().get_entities().empty());
  }

  // advance guards: non-finite inputs run nothing and cannot poison the
  // carry; a huge finite dt is capped, not UB.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    int ticks = 0;
    sim.systems.register_update_system([&](float) { ticks++; });
    sim.begin();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(sim.advance(nan) == 0);
    CHECK(sim.advance(std::numeric_limits<float>::infinity()) == 0);
    sim.speed = nan;
    CHECK(sim.advance(1.f) == 0);
    sim.speed = std::numeric_limits<float>::infinity();
    CHECK(sim.advance(1.f) == 0);
    sim.speed = 1.f;
    CHECK(sim.advance(0.1f) == 1 && ticks == 1);
    sim.set_fixed_step(nan);
    CHECK(sim.fixed_step() == 0.1f);
    sim.set_fixed_step(-1.f);
    CHECK(sim.fixed_step() == 0.1f);
  }
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.1f);
    sim.systems.register_update_system([&](float) { sim.finish(); });
    sim.begin();
    CHECK(sim.advance(1e30f) == 1);
    CHECK(sim.finished());
  }
  // Ticks left unrun by a mid-batch pause are refunded to the carry.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.25f);
    int ticks = 0;
    sim.systems.register_update_system([&](float) {
      if (++ticks == 1) sim.pause();
    });
    sim.begin();
    CHECK(sim.advance(0.875f) == 1);
    sim.resume();
    CHECK(sim.advance(0.125f) == 3);
    CHECK(sim.tick_count() == 4 && ticks == 4);
  }
  // max_fixed_ticks caps an advance batch like fixed_tick_all.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.25f);
    sim.systems.max_fixed_ticks = 2;
    sim.begin();
    CHECK(sim.advance(1.f) == 2);
    CHECK(sim.advance(0.125f) == 0);
    CHECK(sim.advance(0.125f) == 1);
    CHECK(sim.tick_count() == 3);
  }

  // Driver isolation: interleaved drivers move only their own entities,
  // helper spawns land in the stepping driver's world, and the global
  // default collection is untouched.
  {
    EntityID sentinel_id;
    {
      auto scope = EntityHelper::ScopedCollection::use_default();
      Entity &sentinel = EntityHelper::createEntity();
      sentinel.addComponent<Pos>(777.f, 0.f);
      sentinel.addComponent<Health>(999);
      sentinel_id = sentinel.id;
      EntityHelper::merge_entity_arrays();
    }
    const std::size_t global_before =
        EntityHelper::get().default_collection.get_entities().size();

    SimulationDriver sim_a, sim_b;
    for (SimulationDriver *sim : {&sim_a, &sim_b}) {
      sim->set_fixed_step(0.5f);
      sim->systems.register_fixed_update_system(
          std::make_unique<MoveSystem>());
      sim->systems.register_fixed_update_system(
          std::make_unique<DecaySystem>());
    }
    sim_a.systems.register_update_system(make_spawner(6));
    sim_b.systems.register_update_system(make_spawner(3));
    sim_a.systems.register_update_system([&](float) {
      CHECK(&EntityHelper::get_default_collection() == &sim_a.collection());
    });
    populate(sim_a, 3, 1.f);
    populate(sim_b, 2, 10.f);
    const std::string b_before = snapshot(sim_b);

    sim_a.begin();
    sim_b.begin();
    CHECK(sim_a.step(10) == 10);
    CHECK(snapshot(sim_b) == b_before);
    CHECK(sim_b.step(4) == 4);
    CHECK(sim_a.step(5) == 5);

    CHECK(sim_a.collection().get_entities().size() == 6);
    CHECK(sim_b.collection().get_entities().size() == 3);
    const std::string a_snap = snapshot(sim_a);
    const std::string b_snap = snapshot(sim_b);
    CHECK(a_snap != b_snap);
    // B's lead entity: x = 0 + 10 * 0.5 * 4 ticks = 20 (scaled x2 = 40).
    CHECK(b_snap.find("pos=40/") != std::string::npos);

    // The outer binding survives a driver call.
    EntityCollection other;
    {
      EntityHelper::ScopedCollection outer(other);
      CHECK(sim_a.step(1) == 1);
      CHECK(&EntityHelper::get_default_collection() == &other);
    }

    const auto &global = EntityHelper::get().default_collection;
    CHECK(global.get_entities().size() == global_before);
    auto sentinel = global.getEntityForID(sentinel_id);
    CHECK(sentinel.has_value());
    CHECK(sentinel.asE().get<Health>().hp == 999);
    CHECK(sentinel.asE().get<Pos>().x == 777.f);
  }

  // Reset reruns deterministically: ids restart, the rebuilt world steps
  // to the identical snapshot on the same registered systems.
  {
    SimulationDriver sim;
    sim.set_fixed_step(0.5f);
    sim.systems.register_fixed_update_system(std::make_unique<MoveSystem>());
    sim.systems.register_fixed_update_system(std::make_unique<DecaySystem>());
    sim.systems.register_update_system(make_spawner(8));
    sim.reset();
    populate(sim, 5, 1.f);
    sim.begin();
    CHECK(sim.step(60) == 60);
    const std::string first = snapshot(sim);

    sim.reset();
    CHECK(sim.tick_count() == 0 && !sim.finished());
    CHECK(sim.collection().get_entities().empty());
    CHECK(sim.collection().get_temp().empty());
    populate(sim, 5, 1.f);
    sim.begin();
    CHECK(sim.step(60) == 60);
    CHECK(snapshot(sim) == first);
  }

  printf("%d/%d checks passed\n", tests_passed, tests_run);
  return tests_passed == tests_run ? 0 : 1;
}
