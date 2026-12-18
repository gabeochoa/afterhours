
#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>

#include <cstdio>
#include <memory>
#include <vector>

using namespace afterhours;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *expr, int line) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
  }
}
#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

struct Pos : BaseComponent {
  float x = 0;
  Pos() = default;
  explicit Pos(float x_) : x(x_) {}
};

// Bulk world deletion must release the owning membership lists, not just
// drop the entities: without a follow-up query to trigger a rebuild, the
// cached lists are the only remaining owners.
static void test_bulk_delete_releases_membership_ownership() {
  EntityCollection ec;
  ec.createEntity().addComponent<Pos>(1.f);
  ec.merge_entity_arrays();
  // Warm the cache so the membership list owns a shared_ptr.
  CHECK(!EntityQuery(ec).whereHasComponent<Pos>().gen().empty());
  std::weak_ptr<Entity> weak = ec.get_entities()[0];
  const EntityHandle h = ec.handle_for(*ec.get_entities()[0]);
  CHECK(!weak.expired());

  ec.delete_all_entities(false);

  // No follow-up query here: ownership must already be gone.
  CHECK(weak.expired());
  CHECK(!ec.resolve(h).valid());
  CHECK(ec.get_entities().empty());
}

// A level change keeps permanent singletons: they must survive the bulk
// delete and still answer queries afterwards.
static void test_bulk_delete_keeps_permanent_singletons() {
  EntityCollection ec;
  Entity &perm = ec.createPermanentEntity();
  perm.addComponent<Pos>(7.f);
  ec.registerSingleton<Pos>(perm);
  ec.createEntity().addComponent<Pos>(1.f);
  ec.merge_entity_arrays();
  CHECK(EntityQuery(ec).whereHasComponent<Pos>().gen().size() == 2);

  ec.delete_all_entities(false);

  CHECK(ec.has_singleton<Pos>());
  CHECK(ec.get_singleton_cmp<Pos>()->x == 7.f);
  CHECK(EntityQuery(ec).whereHasComponent<Pos>().gen().size() == 1);
}

// Handles from before the bulk delete must never resolve to entities
// created afterwards, even if slots or ids are recycled.
static void test_bulk_delete_stale_handles_do_not_resolve() {
  EntityCollection ec;
  ec.createEntity().addComponent<Pos>(1.f);
  ec.merge_entity_arrays();
  const EntityHandle h = ec.handle_for(*ec.get_entities()[0]);

  ec.delete_all_entities(false);
  ec.createEntity().addComponent<Pos>(2.f);
  ec.merge_entity_arrays();

  CHECK(!ec.resolve(h).valid());
}

// Session reset drops everything, so it must release the cached lists too.
static void test_session_reset_releases_membership_ownership() {
  EntityCollection ec;
  ec.createEntity().addComponent<Pos>(1.f);
  ec.merge_entity_arrays();
  CHECK(!EntityQuery(ec).whereHasComponent<Pos>().gen().empty());
  std::weak_ptr<Entity> weak = ec.get_entities()[0];

  ec.reset_for_new_session();

  CHECK(weak.expired());
  CHECK(ec.get_entities().empty());
}

int main() {
  std::printf("Running membership release tests...\n");
  test_bulk_delete_releases_membership_ownership();
  test_bulk_delete_keeps_permanent_singletons();
  test_bulk_delete_stale_handles_do_not_resolve();
  test_session_reset_releases_membership_ownership();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0) std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}
