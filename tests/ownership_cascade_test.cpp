#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>

#include <cstdio>
#include <memory>
#include <utility>
#include <vector>

using namespace afterhours;

static int tests_run = 0;
static int tests_passed = 0;
static void check(bool cond, const char *expr, const char *file, int line) {
  tests_run++;
  if (cond)
    tests_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (%s:%d)\n", expr, file, line);
}
#define CHECK(expr) check((expr), #expr, __FILE__, __LINE__)

static bool alive(EntityCollection &ec, EntityID id) {
  return ec.getEntityForID(id).has_value();
}

static void kill(EntityCollection &ec, EntityID id) {
  auto e = ec.getEntityForID(id);
  CHECK(e.has_value());
  if (e)
    e.asE().cleanup = true;
  ec.cleanup();
}

static void test_transitive_cascade() {
  EntityCollection ec;
  Entity &owner = ec.createEntity();
  Entity &mid = ec.createEntity();
  Entity &leaf = ec.createEntity();
  Entity &other = ec.createEntity();
  CHECK(ec.declare_ownership(owner, mid));
  CHECK(ec.declare_ownership(mid.id, leaf.id));
  ec.merge_entity_arrays();
  CHECK(ec.owner_of(leaf.id) == mid.id);
  CHECK(ec.owned_entities(owner.id) == std::vector<EntityID>{mid.id});
  kill(ec, owner.id);
  CHECK(!alive(ec, owner.id));
  CHECK(!alive(ec, mid.id));
  CHECK(!alive(ec, leaf.id));
  CHECK(alive(ec, other.id));
}

static void test_temp_owner_cascades_before_merge() {
  EntityCollection ec;
  Entity &owner = ec.createEntity();
  Entity &owned = ec.createEntity();
  CHECK(ec.declare_ownership(owner, owned));
  owner.cleanup = true;
  ec.cleanup();
  CHECK(!alive(ec, owner.id));
  CHECK(!alive(ec, owned.id));
}

static void test_cycles_do_not_hang() {
  EntityCollection ec;
  Entity &a = ec.createEntity();
  Entity &b = ec.createEntity();
  Entity &c = ec.createEntity();
  CHECK(ec.declare_ownership(a, b));
  CHECK(ec.declare_ownership(b, a));
  CHECK(ec.declare_ownership(b, c));
  ec.merge_entity_arrays();
  kill(ec, a.id);
  CHECK(!alive(ec, a.id));
  CHECK(!alive(ec, b.id));
  CHECK(!alive(ec, c.id));
}

static void test_release_and_redeclare_move() {
  EntityCollection ec;
  Entity &a = ec.createEntity();
  Entity &b = ec.createEntity();
  Entity &owned = ec.createEntity();
  CHECK(ec.declare_ownership(a, owned));
  CHECK(ec.declare_ownership(a, owned));
  CHECK(ec.owned_entities(a.id) == std::vector<EntityID>{owned.id});
  CHECK(ec.release_ownership(owned.id));
  CHECK(!ec.release_ownership(owned.id));
  kill(ec, a.id);
  CHECK(alive(ec, owned.id));

  CHECK(ec.declare_ownership(b, owned));
  CHECK(ec.owner_of(owned.id) == b.id);
  kill(ec, b.id);
  CHECK(!alive(ec, owned.id));
}

static void test_declare_rejects_dead_and_nonexistent() {
  EntityCollection ec;
  Entity &owner = ec.createEntity();
  Entity &owned = ec.createEntity();
  Entity &victim = ec.createEntity();
  ec.merge_entity_arrays();
  const EntityID owner_id = owner.id;
  const EntityID owned_id = owned.id;
  const EntityID victim_id = victim.id;
  kill(ec, victim_id);

  CHECK(!ec.declare_ownership(999999, owned_id));
  CHECK(!ec.declare_ownership(owner_id, 999999));
  CHECK(!ec.declare_ownership(-1, owned_id));
  CHECK(!ec.declare_ownership(owner_id, -5));
  CHECK(!ec.declare_ownership(owner_id, owner_id));
  CHECK(!ec.declare_ownership(victim_id, owned_id));
  CHECK(!ec.declare_ownership(owner_id, victim_id));
  CHECK(ec.owner_of(owned_id) == -1);
  CHECK(ec.owned_entities(owner_id).empty());

  EntityCollection other;
  Entity &foreign = other.createEntity();
  other.merge_entity_arrays();
  CHECK(!ec.declare_ownership(foreign.id, owned_id));
  CHECK(!ec.declare_ownership(owner_id, foreign.id));
  CHECK(ec.owner_of(owned_id) == -1);

  CHECK(ec.declare_ownership(owner_id, owned_id));
  kill(ec, owner_id);
  CHECK(!alive(ec, owned_id));
}

static void test_owned_deleted_first_recycled_id_not_inherited() {
  EntityCollection ec;
  Entity &owner = ec.createEntity();
  Entity &owned = ec.createEntity();
  const EntityID owner_id = owner.id;
  const EntityID owned_id = owned.id;
  CHECK(ec.declare_ownership(owner, owned));
  ec.merge_entity_arrays();
  kill(ec, owned_id);
  CHECK(ec.owner_of(owned_id) == -1);
  Entity &fresh = ec.createEntity();
  CHECK(fresh.id == owned_id);
  const EntityID fresh_id = fresh.id;
  ec.merge_entity_arrays();
  kill(ec, owner_id);
  CHECK(alive(ec, fresh_id));
}

static void test_dead_owner_id_recycled_inherits_nothing() {
  EntityCollection ec;
  Entity &owned = ec.createEntity();
  Entity &victim = ec.createEntity();
  const EntityID owned_id = owned.id;
  const EntityID victim_id = victim.id;
  ec.merge_entity_arrays();
  kill(ec, victim_id);
  CHECK(!ec.declare_ownership(victim_id, owned_id));
  Entity &fresh = ec.createEntity();
  CHECK(fresh.id == victim_id);
  const EntityID fresh_id = fresh.id;
  ec.merge_entity_arrays();
  CHECK(ec.owner_of(owned_id) == -1);
  kill(ec, fresh_id);
  CHECK(alive(ec, owned_id));
}

static void test_delete_all_false_permanent_interaction() {
  {
    EntityCollection ec;
    Entity &owner = ec.createEntity();
    Entity &perm_owned = ec.createPermanentEntity();
    const EntityID owner_id = owner.id;
    const EntityID perm_id = perm_owned.id;
    CHECK(ec.declare_ownership(owner, perm_owned));
    ec.merge_entity_arrays();
    ec.delete_all_entities(false);
    CHECK(!alive(ec, owner_id));
    CHECK(alive(ec, perm_id));
    CHECK(ec.owner_of(perm_id) == -1);
  }
  {
    EntityCollection ec;
    Entity &perm_owner = ec.createPermanentEntity();
    Entity &owned = ec.createEntity();
    const EntityID perm_id = perm_owner.id;
    const EntityID owned_id = owned.id;
    CHECK(ec.declare_ownership(perm_owner, owned));
    ec.merge_entity_arrays();
    ec.delete_all_entities(false);
    CHECK(alive(ec, perm_id));
    CHECK(!alive(ec, owned_id));
    CHECK(ec.owned_entities(perm_id).empty());
    CHECK(ec.owner_of(owned_id) == -1);
  }
  {
    EntityCollection ec;
    Entity &owner = ec.createEntity();
    Entity &perm_owned = ec.createPermanentEntity();
    const EntityID owner_id = owner.id;
    const EntityID perm_id = perm_owned.id;
    CHECK(ec.declare_ownership(owner, perm_owned));
    ec.merge_entity_arrays();
    kill(ec, owner_id);
    CHECK(!alive(ec, perm_id));
  }
}

static void test_replace_all_and_reset_clear_ownership() {
  {
    EntityCollection ec;
    Entity &owner = ec.createEntity();
    Entity &owned = ec.createEntity();
    const EntityID owner_id = owner.id;
    const EntityID owned_id = owned.id;
    CHECK(ec.declare_ownership(owner, owned));
    ec.merge_entity_arrays();

    Entities replacement;
    replacement.push_back(std::make_shared<Entity>(owner_id));
    replacement.push_back(std::make_shared<Entity>(owned_id));
    ec.replace_all_entities(std::move(replacement));
    CHECK(alive(ec, owner_id));
    CHECK(alive(ec, owned_id));
    CHECK(ec.owner_of(owned_id) == -1);
    CHECK(ec.owned_entities(owner_id).empty());
    kill(ec, owner_id);
    CHECK(alive(ec, owned_id));
  }
  {
    EntityCollection ec;
    Entity &owner = ec.createEntity();
    Entity &owned = ec.createEntity();
    const EntityID owner_id = owner.id;
    const EntityID owned_id = owned.id;
    CHECK(ec.declare_ownership(owner, owned));
    ec.merge_entity_arrays();
    ec.reset_for_new_session();
    CHECK(ec.owner_of(owned_id) == -1);
    CHECK(ec.owned_entities(owner_id).empty());
    Entity &new_owner = ec.createEntity();
    Entity &new_owned = ec.createEntity();
    const EntityID new_owner_id = new_owner.id;
    const EntityID new_owned_id = new_owned.id;
    CHECK(ec.declare_ownership(new_owner, new_owned));
    ec.merge_entity_arrays();
    kill(ec, new_owner_id);
    CHECK(!alive(ec, new_owned_id));
  }
}

static void test_swap_ownership_maps_composes_with_contents_swap() {
  EntityCollection a;
  EntityCollection b;
  Entity &a_owner = a.createEntity();
  Entity &a_owned = a.createEntity();
  Entity &b_owner = b.createEntity();
  Entity &b_owned = b.createEntity();
  const EntityID a_owner_id = a_owner.id;
  const EntityID a_owned_id = a_owned.id;
  const EntityID b_owner_id = b_owner.id;
  const EntityID b_owned_id = b_owned.id;
  CHECK(a.declare_ownership(a_owner, a_owned));
  CHECK(b.declare_ownership(b_owner, b_owned));
  a.merge_entity_arrays();
  b.merge_entity_arrays();

  using std::swap;
  swap(a.entities_DO_NOT_USE, b.entities_DO_NOT_USE);
  swap(a.temp_entities, b.temp_entities);
  swap(a.permanent_ids, b.permanent_ids);
  swap(a.singletonMap, b.singletonMap);
  swap(a.slots, b.slots);
  swap(a.free_slots, b.free_slots);
  swap(a.id_to_slot, b.id_to_slot);
  swap(a.entity_pool_, b.entity_pool_);
  swap(a.max_pool_size_, b.max_pool_size_);
  swap(a.free_ids_, b.free_ids_);
  swap(a.version, b.version);
  swap(a.indexes, b.indexes);
  swap(a.indexed_version, b.indexed_version);
  a.swap_ownership_maps(b);
  ++a.version;
  ++b.version;
  a.invalidate_indexes();
  b.invalidate_indexes();

  CHECK(a.owner_of(b_owned_id) == b_owner_id);
  CHECK(a.owned_entities(b_owner_id) == std::vector<EntityID>{b_owned_id});
  CHECK(b.owner_of(a_owned_id) == a_owner_id);
  CHECK(b.owned_entities(a_owner_id) == std::vector<EntityID>{a_owned_id});

  kill(a, b_owner_id);
  CHECK(!alive(a, b_owned_id));
  CHECK(alive(b, a_owned_id));
  kill(b, a_owner_id);
  CHECK(!alive(b, a_owned_id));
}

static void test_entity_helper_forwards_ownership() {
  EntityHelper::delete_all_entities_NO_REALLY_I_MEAN_ALL();
  Entity &owner = EntityHelper::createEntity();
  Entity &owned = EntityHelper::createEntity();
  const EntityID owner_id = owner.id;
  const EntityID owned_id = owned.id;
  CHECK(EntityHelper::declare_ownership(owner, owned));
  CHECK(!EntityHelper::declare_ownership(999999, owned_id));
  EntityHelper::merge_entity_arrays();
  CHECK(EntityHelper::owner_of(owned_id) == owner_id);
  CHECK(EntityHelper::owned_entities(owner_id) ==
        std::vector<EntityID>{owned_id});
  owner.cleanup = true;
  EntityHelper::cleanup();
  CHECK(!EntityHelper::getEntityForID(owned_id).has_value());
  EntityHelper::delete_all_entities_NO_REALLY_I_MEAN_ALL();
}

int main() {
  printf("Running ownership cascade tests...\n\n");
  printf("  transitive_cascade\n");
  test_transitive_cascade();
  printf("  temp_owner_cascades_before_merge\n");
  test_temp_owner_cascades_before_merge();
  printf("  cycles_do_not_hang\n");
  test_cycles_do_not_hang();
  printf("  release_and_redeclare_move\n");
  test_release_and_redeclare_move();
  printf("  declare_rejects_dead_and_nonexistent\n");
  test_declare_rejects_dead_and_nonexistent();
  printf("  owned_deleted_first_recycled_id_not_inherited\n");
  test_owned_deleted_first_recycled_id_not_inherited();
  printf("  dead_owner_id_recycled_inherits_nothing\n");
  test_dead_owner_id_recycled_inherits_nothing();
  printf("  delete_all_false_permanent_interaction\n");
  test_delete_all_false_permanent_interaction();
  printf("  replace_all_and_reset_clear_ownership\n");
  test_replace_all_and_reset_clear_ownership();
  printf("  swap_ownership_maps_composes_with_contents_swap\n");
  test_swap_ownership_maps_composes_with_contents_swap();
  printf("  entity_helper_forwards_ownership\n");
  test_entity_helper_forwards_ownership();
  printf("\n%d/%d tests passed.\n", tests_passed, tests_run);
  if (tests_passed != tests_run) {
    printf("SOME TESTS FAILED!\n");
    return 1;
  }
  printf("ALL TESTS PASSED.\n");
  return 0;
}
