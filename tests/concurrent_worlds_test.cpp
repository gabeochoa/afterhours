// Two worlds, two owning threads, and a reset that has to mind the
// neighbours. This is an ordinary test in ALL_TESTS -- the assertions
// are deterministic and nothing sleeps -- but it's written to also be
// the ThreadSanitizer run:
//
//   make -C tests concurrent_worlds_tsan
//
// TSan is the only thing that can see the shared state this contract
// is about, so the concurrent half deliberately touches more than the
// collections: SystemManager::run (frame clock, running-system name),
// indexes and membership caches (their counters are process-wide),
// a missing singleton (its warn-once gate), warn_once itself, plain
// logging, and first use of EntityHelper. A test that only created
// entities would pass TSan while every one of those raced.
//
// Order matters. The sole-collection reset runs first, while this
// process really does hold one world, and the concurrent half runs
// last so EntityHelper's default collection is created by racing
// threads rather than by an earlier sequential check.

#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/warn_once.h>

using namespace afterhours;

namespace {

int checks = 0;
int failures = 0;
void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s\n", what);
  }
}

struct Pos : BaseComponent { int x = 0; };
struct Vel : BaseComponent { int x = 0; };
struct Team : BaseComponent { int id = 0; };
struct Score : BaseComponent { int value = 0; };
struct NeverRegistered : BaseComponent { int value = 0; };

struct Move : System<Pos, Vel> {
  void for_each_with(Entity &, Pos &pos, Vel &vel, float) override {
    pos.x += vel.x;
  }
};

struct Gate {
  std::mutex mutex;
  std::condition_variable cv;
  int waiting = 0;
  bool open = false;
  void arrive_and_wait(int total) {
    std::unique_lock lock(mutex);
    if (++waiting == total) {
      open = true;
      cv.notify_all();
    }
    cv.wait(lock, [&] { return open; });
  }
};

std::set<EntityID> ids_of(const EntityCollection &c) {
  std::set<EntityID> ids;
  for (const auto &sp : c.get_entities())
    if (sp)
      ids.insert(sp->id);
  for (const auto &sp : c.get_temp())
    if (sp)
      ids.insert(sp->id);
  return ids;
}

bool disjoint(const std::set<EntityID> &a, const std::set<EntityID> &b) {
  for (const EntityID id : a)
    if (b.contains(id))
      return false;
  return true;
}

void build(EntityCollection &c, int count, int score, int speed = 1) {
  Entity &host = c.createPermanentEntity();
  host.addComponent<Score>().value = score;
  c.registerSingleton<Score>(host);
  for (int i = 0; i < count; i++) {
    Entity &e = c.createEntity();
    e.addComponent<Pos>().x = i;
    e.addComponent<Vel>().x = speed;
    e.addComponent<Team>().id = i % 4;
  }
  c.merge_entity_arrays();
}

// ------------------------------------------------------------ sequential

void sole_collection_keeps_identical_reset() {
  EntityCollection only;
  only.reset_for_new_session();
  build(only, 5, 7);
  const auto first = ids_of(only);
  check(!first.empty() && *first.begin() == 0,
        "a sole collection starts ids at 0");
  only.reset_for_new_session();
  build(only, 5, 7);
  check(ids_of(only) == first,
        "a sole collection still rebuilds with identical ids");
}

void untouched_collection_does_not_block() {
  EntityCollection world;
  EntityCollection untouched; // a default or UI collection nobody used
  (void)untouched;
  world.reset_for_new_session();
  build(world, 3, 1);
  check(*ids_of(world).begin() == 0,
        "a collection that never held an entity doesn't block the reset");
}

void reset_beside_a_live_world() {
  EntityCollection keeper;
  EntityCollection guest;
  keeper.add_index<Team>([](const Team &t) { return t.id; });
  guest.add_index<Team>([](const Team &t) { return t.id; });
  build(keeper, 20, 100);
  build(guest, 20, 200);

  const auto keeper_ids = ids_of(keeper);
  const auto guest_ids = ids_of(guest);
  std::vector<EntityHandle> keeper_handles;
  for (const auto &sp : keeper.get_entities())
    keeper_handles.push_back(keeper.handle_for(*sp));
  check(disjoint(keeper_ids, guest_ids), "two worlds start disjoint");

  const auto generation = guest.session_generation();
  guest.reset_for_new_session();
  check(guest.get_entities().empty() && guest.get_temp().empty() &&
            !guest.has_singleton<Score>(),
        "the reset world is actually empty");
  check(guest.session_generation() == generation + 1,
        "the reset still bumps its own session generation");

  build(guest, 20, 201);
  check(ids_of(keeper) == keeper_ids, "the live world kept every id");
  check(disjoint(ids_of(keeper), ids_of(guest)),
        "the rebuilt world didn't take a live id");
  check(ids_of(guest) == guest_ids,
        "the rebuilt world recycled exactly the ids it gave back");

  bool handles_hold = true;
  for (size_t i = 0; i < keeper_handles.size(); i++) {
    const OptEntity e = keeper.resolve(keeper_handles[i]);
    handles_hold &= e && e.asE().id == keeper.get_entities()[i]->id;
  }
  check(handles_hold, "handles into the live world still resolve");
  check(keeper.get_singleton_cmp<Score>()->value == 100 &&
            guest.get_singleton_cmp<Score>()->value == 201,
        "each world kept its own singleton");
  check(keeper.indexed<Team, int>(2).size() == 5,
        "the live world's index still answers");

  // Resetting the keeper in turn has to be just as careful with the
  // guest.
  const auto guest_now = ids_of(guest);
  keeper.reset_for_new_session();
  build(keeper, 30, 101);
  check(disjoint(ids_of(keeper), guest_now) && ids_of(guest) == guest_now,
        "the second reset is careful too, even growing past its old size");
}

void alias_reset_does_not_recycle_the_owner() {
  EntityCollection owner;
  EntityCollection alias;
  Entity &root = owner.createPermanentEntity();
  root.addComponent<Score>().value = 9;
  const EntityID root_id = root.id;
  alias.temp_entities.push_back(owner.temp_entities.back());
  owner.merge_entity_arrays();
  alias.merge_entity_arrays();
  build(alias, 10, 3);

  alias.reset_for_new_session();
  build(alias, 10, 4);
  check(owner.getEntityForID(root_id).valid() &&
            owner.getEntityForID(root_id).asE().get<Score>().value == 9,
        "resetting an alias leaves the owner's entity alone");
  check(!ids_of(alias).contains(root_id),
        "the alias never recycles an id it only borrowed");
}

// ------------------------------------------------------------ concurrent

constexpr int kWorlds = 4;
constexpr int kEntities = 40;
constexpr int kFrames = 60;

void concurrent_worlds() {
  std::vector<std::unique_ptr<EntityCollection>> worlds;
  for (int i = 0; i < kWorlds; i++)
    worlds.push_back(std::make_unique<EntityCollection>());
  Gate gate;
  std::vector<int> query_totals(static_cast<size_t>(kWorlds), 0);
  std::vector<std::thread> threads;

  for (int w = 0; w < kWorlds; w++) {
    threads.emplace_back([&, w] {
      EntityCollection &world = *worlds[static_cast<size_t>(w)];
      gate.arrive_and_wait(kWorlds);
      // First use of the default collection, from every thread at
      // once. The worlds below don't use it; creating it is the point.
      (void)EntityHelper::get();

      EntityHelper::ScopedCollection binding(world);
      world.add_index<Team>([](const Team &t) { return t.id; });
      build(world, kEntities, 1000 + w, w + 1);

      SystemManager systems;
      systems.register_update_system(std::make_unique<Move>());
      for (int frame = 0; frame < kFrames; frame++) {
        // A scratch entity every frame, so id allocation, the free
        // list, slot tables and caches all stay busy.
        Entity &scratch = world.createEntity();
        scratch.addComponent<Pos>().x = -1;
        scratch.addComponent<Team>().id = 9;
        world.merge_entity_arrays();
        scratch.cleanup = true;

        systems.run(1.f / 60.f);

        const auto found =
            EntityQuery(world).whereHasComponent<Pos, Vel>().gen();
        query_totals[static_cast<size_t>(w)] +=
            static_cast<int>(found.size());
        query_totals[static_cast<size_t>(w)] += static_cast<int>(
            EntityQuery(world).whereIndexed<Team, int>(2).gen().size());
        (void)world.get_singleton_cmp<NeverRegistered>();
        warn_once(1, "concurrent worlds share one warn-once gate");
        if (frame % 20 == 0)
          log_info("world {} frame {}", w, frame);
      }
    });
  }
  for (auto &thread : threads)
    thread.join();

  for (int w = 0; w < kWorlds; w++) {
    EntityCollection &world = *worlds[static_cast<size_t>(w)];
    check(static_cast<int>(world.get_entities().size()) == kEntities + 1,
          "every world kept its entities plus its singleton host");
    // Each entity started at its index and moved w+1 per frame. The
    // scratch had no Vel, so it never moved anything.
    long long sum = 0;
    for (const auto &sp : world.get_entities())
      if (sp->has<Vel>())
        sum += sp->get<Pos>().x;
    long long expected = 0;
    for (int i = 0; i < kEntities; i++)
      expected += i + (w + 1) * kFrames;
    check(sum == expected, "every world simulated its own entities exactly");
    check(world.get_singleton_cmp<Score>()->value == 1000 + w,
          "singletons didn't cross worlds");
    // 40 movers and 10 of team 2, every frame.
    check(query_totals[static_cast<size_t>(w)] ==
              kFrames * (kEntities + kEntities / 4),
          "queries and indexes answered for their own world");
  }

  std::set<EntityID> all;
  size_t total = 0;
  for (const auto &world : worlds) {
    const auto ids = ids_of(*world);
    total += ids.size();
    all.insert(ids.begin(), ids.end());
  }
  check(all.size() == total, "no two worlds ever held the same entity id");
}

void reset_while_the_neighbour_runs() {
  EntityCollection keeper;
  EntityCollection guest;
  build(keeper, 30, 500, 2);
  build(guest, 30, 600);
  const auto keeper_ids = ids_of(keeper);

  Gate gate;
  std::thread running([&] {
    gate.arrive_and_wait(2);
    EntityHelper::ScopedCollection binding(keeper);
    SystemManager systems;
    systems.register_update_system(std::make_unique<Move>());
    for (int frame = 0; frame < 200; frame++) {
      Entity &scratch = keeper.createEntity();
      scratch.addComponent<Pos>();
      keeper.merge_entity_arrays();
      scratch.cleanup = true;
      systems.run(1.f / 60.f);
      (void)EntityQuery(keeper).whereHasComponent<Pos>().gen();
    }
  });
  std::thread resetting([&] {
    gate.arrive_and_wait(2);
    for (int session = 0; session < 50; session++) {
      guest.reset_for_new_session();
      build(guest, 30, 600 + session);
    }
  });
  running.join();
  resetting.join();

  check(ids_of(keeper) == keeper_ids,
        "fifty resets beside it didn't touch the running world");
  check(disjoint(ids_of(keeper), ids_of(guest)),
        "the repeatedly reset world never landed on a live id");
  check(keeper.get_singleton_cmp<Score>()->value == 500 &&
            guest.get_singleton_cmp<Score>()->value == 649,
        "both worlds kept their own session state");
  long long sum = 0;
  for (const auto &sp : keeper.get_entities())
    if (sp->has<Vel>())
      sum += sp->get<Pos>().x;
  long long expected = 0;
  for (int i = 0; i < 30; i++)
    expected += i + 2 * 200;
  check(sum == expected, "the running world simulated undisturbed");
}

} // namespace

int main() {
  sole_collection_keeps_identical_reset();
  untouched_collection_does_not_block();
  reset_beside_a_live_world();
  alias_reset_does_not_recycle_the_owner();
  concurrent_worlds();
  reset_while_the_neighbour_runs();

  std::printf("concurrent_worlds_test: %d/%d\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
