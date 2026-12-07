
#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>

#include <cstdio>
#include <memory>
#include <stdexcept>
#include <vector>

using namespace afterhours;

static int checks = 0, failures = 0;
static void check(bool c, const char *e, int l) {
  checks++;
  if (!c) { failures++; std::fprintf(stderr, "  FAIL: %s (line %d)\n", e, l); }
}
#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

struct Wallet : BaseComponent { int coins = 0; };
struct Health : BaseComponent { int hp = 0; };

struct Snapshot { int wallet; std::vector<int> hps; };

static void build(EntityCollection &c, const Snapshot &s) {
  Entity &w = c.createEntity();
  w.addComponent<Wallet>().coins = s.wallet;
  c.registerSingleton<Wallet>(w);
  for (int hp : s.hps) c.createEntity().addComponent<Health>().hp = hp;
  c.merge_entity_arrays();
}

static bool valid(EntityCollection &c) {
  if (!c.has_singleton<Wallet>() || c.get_singleton_cmp<Wallet>()->coins < 0)
    return false;
  for (auto &sp : c.get_entities())
    if (sp && sp->has<Health>() && sp->get<Health>().hp < 0) return false;
  return true;
}

static std::vector<int> hps(EntityCollection &c) {
  std::vector<int> out;
  for (auto &sp : c.get_entities())
    if (sp && sp->has<Health>()) out.push_back(sp->get<Health>().hp);
  return out;
}

int main() {
  EntityCollection live;
  build(live, {.wallet = 10, .hps = {5, 7}});
  EntityHandle old_handle = live.handle_for(*live.get_entities()[0]);
  CHECK(old_handle.valid());

  // Live configuration and caches the swap must preserve or rebuild, not lose.
  live.reserve_entities(100);
  CHECK(live.max_pool_size_ == 200);
  live.add_index<Health>([](const Health &h) { return h.hp; });
  CHECK(live.membership_for(components::get_type_id<Health>()).size() == 2);

  // Push the live version well past anything a small staged world reaches,
  // so a swapped-in version would visibly go backward.
  for (int i = 0; i < 8; i++) {
    Entity &churn = live.createEntity();
    churn.addComponent<Health>().hp = 1000 + i;
    live.merge_entity_arrays();
    live.markIDForCleanup(churn.id);
    live.cleanup();
  }
  CHECK(live.indexed<Health>(5).size() == 1);

  Entity &perm = live.createPermanentEntity();
  perm.addComponent<Health>().hp = 77;
  live.merge_entity_arrays();
  Entity &temp = live.createEntity();
  temp.addComponent<Health>().hp = 88;
  const EntityID perm_id = perm.id;
  const EntityID temp_id = temp.id;
  std::weak_ptr<Entity> old_world = live.get_entities()[0];

  const std::size_t version_before = live.version;
  const std::uint64_t session_before = live.session_generation();

  StagedRestore restore;
  static_assert(noexcept(restore.discard()));
  build(restore.staging(), {.wallet = 99, .hps = {1, 2, 3}});
  restore.staging().createPermanentEntity().addComponent<Health>().hp = 42;
  restore.staging().merge_entity_arrays();
  // A registration only the staged world has must not travel into live.
  restore.staging().add_index<Wallet>([](const Wallet &w) { return w.coins; });
  EntityHandle staged_handle =
      restore.staging().handle_for(*restore.staging().get_entities()[0]);
  CHECK(staged_handle.valid());

  CHECK(live.get_singleton_cmp<Wallet>()->coins == 10);
  CHECK(hps(live) == std::vector<int>({5, 7, 77}));
  CHECK(restore.commit_if(live, valid));
  CHECK(live.get_singleton_cmp<Wallet>()->coins == 99);
  CHECK(hps(live) == std::vector<int>({1, 2, 3, 42}));
  CHECK(!restore.commit(live));

  // No pre-commit handle survives: not the old world's, not the staged
  // world's. Re-derived handles resolve.
  CHECK(!live.resolve(old_handle).has_value());
  CHECK(!live.resolve(staged_handle).has_value());
  EntityHandle new_handle = live.handle_for(*live.get_entities()[0]);
  CHECK(new_handle.valid());
  CHECK(new_handle != old_handle);
  CHECK(new_handle != staged_handle);
  CHECK(live.resolve(new_handle).has_value());
  CHECK(live.resolve(new_handle).asE().id == live.get_entities()[0]->id);

  // Version and session generation only move forward, by the swap's bump.
  CHECK(live.version == version_before + 1);
  CHECK(live.session_generation() == session_before + 1);

  // Live registration and pool config survive; buckets rebuild over the
  // new contents and old keys are gone.
  CHECK(live.max_pool_size_ == 200);
  CHECK(live.indexes.size() == 1);
  CHECK(live.indexed<Health>(1).size() == 1);
  CHECK(live.indexed<Health>(2).size() == 1);
  CHECK(live.indexed<Health>(5).empty());
  CHECK(live.indexed<Health>(77).empty());
  CHECK(live.indexed<Health>(42).size() == 1 &&
        live.resolve(live.indexed<Health>(42)[0]).has_value());

  // The old world is gone entire, permanent and unmerged temp included,
  // and nothing in a cache keeps it alive.
  CHECK(!live.getEntityForID(perm_id).has_value());
  CHECK(!live.getEntityForID(temp_id).has_value());
  live.merge_entity_arrays();
  CHECK(hps(live) == std::vector<int>({1, 2, 3, 42}));
  CHECK(old_world.expired());

  bool ok = staged_restore(live, [](EntityCollection &c) {
    build(c, {.wallet = 50, .hps = {3, -1}});
  }, valid);
  CHECK(!ok);
  CHECK(live.get_singleton_cmp<Wallet>()->coins == 99);
  CHECK(hps(live) == std::vector<int>({1, 2, 3, 42}));

  ok = staged_restore(live, [](EntityCollection &c) {
    build(c, {.wallet = 1, .hps = {9}});
    throw std::runtime_error("decode failed");
  }, valid);
  CHECK(!ok);
  CHECK(live.get_singleton_cmp<Wallet>()->coins == 99);
  CHECK(hps(live) == std::vector<int>({1, 2, 3, 42}));

  {
    StagedRestore r;
    build(r.staging(), {.wallet = 123, .hps = {42}});
    r.discard();
  }
  CHECK(live.get_singleton_cmp<Wallet>()->coins == 99);

  // Permanency travels with the staged world; staged temp entities are
  // merged by commit, live temp entities do not reappear after it.
  {
    EntityCollection live2;
    build(live2, {.wallet = 10, .hps = {5}});
    Entity &p = live2.createPermanentEntity();
    p.addComponent<Health>().hp = 77;
    live2.merge_entity_arrays();
    Entity &t = live2.createEntity();
    t.addComponent<Health>().hp = 88;
    const EntityID live_perm_id = p.id;
    const EntityID live_temp_id = t.id;

    StagedRestore r;
    Entity &w = r.staging().createEntity();
    w.addComponent<Wallet>().coins = 3;
    r.staging().registerSingleton<Wallet>(w);
    r.staging().createPermanentEntity().addComponent<Health>().hp = 42;
    // Deliberately unmerged: commit merges staged temp entities.
    CHECK(r.commit(live2));
    CHECK(hps(live2) == std::vector<int>({42}));
    CHECK(!live2.getEntityForID(live_perm_id).has_value());
    CHECK(!live2.getEntityForID(live_temp_id).has_value());
    live2.merge_entity_arrays();
    CHECK(hps(live2) == std::vector<int>({42}));
    live2.delete_all_entities(false);
    CHECK(hps(live2) == std::vector<int>({42}));
    CHECK(live2.get_entities().size() == 1);
  }

  // A handle deleted before commit must not resurrect when the staged
  // entity lands in its slot, and slot reuse afterwards must not either.
  {
    EntityCollection live3;
    Entity &a = live3.createEntity();
    a.addComponent<Health>().hp = 5;
    live3.merge_entity_arrays();
    EntityHandle stale = live3.handle_for(a);
    live3.markIDForCleanup(a.id);
    live3.cleanup();
    CHECK(!live3.resolve(stale).has_value());

    StagedRestore r;
    build(r.staging(), {.wallet = 7, .hps = {9}});
    CHECK(r.commit(live3));
    CHECK(!live3.resolve(stale).has_value());
    CHECK(live3.resolve(live3.handle_for(*live3.get_entities()[0]))
              .has_value());

    live3.createEntity().addComponent<Health>().hp = 11;
    live3.merge_entity_arrays();
    CHECK(!live3.resolve(stale).has_value());
  }

  // The incoming generation bumped by one can land on the outgoing world's
  // generation for the slot (live gen 2, staged gen 1): that handle must
  // stay dead too.
  {
    EntityCollection live4;
    Entity &a = live4.createEntity();
    a.addComponent<Health>().hp = 5;
    live4.merge_entity_arrays();
    live4.markIDForCleanup(a.id);
    live4.cleanup();
    Entity &b = live4.createEntity();
    b.addComponent<Health>().hp = 6;
    live4.merge_entity_arrays();
    EntityHandle reused_slot = live4.handle_for(b);
    CHECK(live4.resolve(reused_slot).has_value());

    StagedRestore r;
    build(r.staging(), {.wallet = 7, .hps = {9}});
    CHECK(r.commit(live4));
    CHECK(!live4.resolve(reused_slot).has_value());
  }

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}
