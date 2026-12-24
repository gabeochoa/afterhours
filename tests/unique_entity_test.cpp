#include <afterhours/src/core/entity_helper.h>

#include <cstdio>
#include <string>

using namespace afterhours;
static int run_count = 0, passed = 0;
static void check(bool c, const std::string &what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
struct Camera : BaseComponent {};
struct Controlled : BaseComponent {};
struct Prop : BaseComponent {};

int main() {
  EntityCollection coll;
  auto &stats = EntityCollection::stats();
  check(!coll.get_unique_entity<Camera, Controlled>(), "empty is empty");

  Entity &camera_only = coll.createEntity();
  camera_only.addComponent<Camera>();
  Entity &player = coll.createEntity();
  player.addComponent<Camera>();
  player.addComponent<Controlled>();
  for (int i = 0; i < 50; ++i) coll.createEntity().addComponent<Prop>();
  check(!coll.get_unique_entity<Camera, Controlled>(),
        "temp entities wait for the merge, like a query");
  coll.merge_entity_arrays();

  stats.unique_entity_scans = 0;
  auto found = coll.get_unique_entity<Camera, Controlled>();
  check(found && found.asE().id == player.id, "finds the pair, not camera-only");
  check(coll.get_unique_entity<Controlled, Camera>().asE().id == player.id,
        "component order is the same cache entry");
  for (int i = 0; i < 100; ++i) (void)coll.get_unique_entity<Camera, Controlled>();
  check(stats.unique_entity_scans == 1, "a hundred reads, one scan");

  // An unrelated component does not invalidate; a named one does.
  camera_only.addComponent<Prop>();
  (void)coll.get_unique_entity<Camera, Controlled>();
  check(stats.unique_entity_scans == 1, "unrelated component keeps the cache");
  player.removeComponent<Controlled>();
  check(!coll.get_unique_entity<Camera, Controlled>(), "removal is seen");
  check(stats.unique_entity_scans == 2, "and rescanned once");
  player.addComponent<Controlled>();
  check(coll.get_unique_entity<Camera, Controlled>().asE().id == player.id,
        "re-adding is seen");

  // Cleanup marking bumps no generation, so the entry itself is checked.
  player.cleanup = true;
  check(!coll.get_unique_entity<Camera, Controlled>(),
        "marked for cleanup is not handed back");
  player.cleanup = false;
  // The rescan above cached "none" at this version/generation; un-marking
  // by hand is not a supported resurrection, so prove the supported path:
  // a component change makes it visible again.
  player.removeComponent<Controlled>();
  player.addComponent<Controlled>();
  check(coll.get_unique_entity<Camera, Controlled>().asE().id == player.id,
        "visible again after a real change");

  // Several matches: first in entity order, said out loud in the log.
  Entity &second = coll.createEntity();
  second.addComponent<Camera>();
  second.addComponent<Controlled>();
  coll.merge_entity_arrays();
  check(coll.get_unique_entity<Camera, Controlled>().asE().id == player.id,
        "several matches return the first");
  coll.markIDForCleanup(player.id);
  coll.cleanup();
  check(coll.get_unique_entity<Camera, Controlled>().asE().id == second.id,
        "deleting the first finds the next, not a kept-alive corpse");

  // Collections do not share an answer.
  EntityCollection other;
  Entity &elsewhere = other.createEntity();
  elsewhere.addComponent<Camera>();
  elsewhere.addComponent<Controlled>();
  other.merge_entity_arrays();
  check(other.get_unique_entity<Camera, Controlled>().asE().id == elsewhere.id,
        "second collection has its own player");
  check(coll.get_unique_entity<Camera, Controlled>().asE().id == second.id,
        "first collection keeps its own");

  EntityHelper::set_default_collection(&coll);
  check(EntityHelper::get_unique_entity<Camera, Controlled>().asE().id == second.id,
        "helper forwards to the default collection");
  EntityHelper::set_default_collection(nullptr);

  std::printf("unique_entity_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}
