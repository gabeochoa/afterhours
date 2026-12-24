#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/app.h>
#include <afterhours/src/plugins/ui/ui_collection.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

using namespace afterhours;
using namespace afterhours::testing;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

struct Marker : BaseComponent { int id = 0; };
static EntityID marked_by_handler = -1;
static int seen = 0;

struct MyCommand : System<PendingE2ECommand> {
  void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("my_cmd")) return;
    seen++;
    if (seen == 1) {
      for (auto &sp : EntityHelper::get_entities())
        if (sp && sp->id == marked_by_handler) sp->cleanup = true;
      Entity &fresh = EntityHelper::createEntity();
      fresh.addComponent<Marker>().id = 7;
    }
    cmd.consume();
  }
};

static int count_commands(EntityCollection &ec) {
  int n = 0;
  for (auto &sp : ec.get_entities())
    if (sp && sp->has<PendingE2ECommand>()) n++;
  return n;
}
// By marker: a swept id can be handed straight back out.
static bool present(EntityCollection &ec, int marker) {
  for (auto &sp : ec.get_entities())
    if (sp && sp->has<Marker>() && sp->get<Marker>().id == marker) return true;
  return false;
}
static bool id_present(EntityCollection &ec, EntityID id) {
  for (auto &sp : ec.get_entities())
    if (sp && sp->id == id) return true;
  return false;
}

int main() {
  EntityCollection collection;
  // Pooling on, so swept shells really get recycled.
  collection.reserve_entities(64);
  EntityHelper::set_default_collection(&collection);

  Entity &game = collection.createEntity();
  game.addComponent<Marker>().id = 1;
  marked_by_handler = game.id;
  Entity &keeper = collection.createEntity();
  keeper.addComponent<Marker>().id = 2;
  collection.merge_entity_arrays();

  auto &ui_collection = ui::UICollectionHolder::get().collection;
  Entity &ui_entity = ui_collection.createEntity();
  const EntityID ui_id = ui_entity.id;
  ui_collection.merge_entity_arrays();
  ui_entity.cleanup = true;

  const auto script =
      std::filesystem::temp_directory_path() / "e2e_tick_cleanup.e2e";
  {
    std::ofstream out(script);
    for (int i = 0; i < 12; i++) out << "my_cmd\n";
  }
  std::string path = script.string();
  char a0[] = "game", a1[] = "--test-script";
  char *argv[] = {a0, a1, path.data()};
  auto app = E2EApp::create(3, argv, [](SystemManager &sm) {
    sm.register_update_system(std::make_unique<MyCommand>());
  });
  check(app != nullptr, "a script makes an app");
  if (!app) return 1;

  SystemManager game_systems;
  int game_frames = 0;
  game_systems.register_update_system([&](float) { game_frames++; });

  int most_commands = 0;
  for (int i = 0; i < 60 && !app->finished(); i++) {
    app->tick(1.f / 60.f);
    game_systems.tick_all(collection.get_entities_for_mod(), 1.f / 60.f);
    most_commands = std::max(most_commands, count_commands(collection));
    Entity &churn = collection.createEntity();
    churn.addComponent<Marker>().id = 100 + i;
    collection.merge_entity_arrays();
  }
  printf("  commands handled %d, most alive at once %d, game frames %d\n",
         seen, most_commands, game_frames);
  check(seen == 12, "every command ran");
  check(app->finished() && app->finish() == 0, "the script passes");
  check(most_commands <= 1,
        "consumed commands don't pile up under a tick_all host");
  check(count_commands(collection) == 0, "none are left at the end");
  check(present(collection, 1),
        "a game entity marked in the same tick stays the game's to sweep");
  check(present(collection, 7),
        "an entity spawned in that tick survives it");
  check(present(collection, 2), "unmarked game entities stay");
  check(id_present(ui_collection, ui_id),
        "the UI collection isn't E2EApp's to sweep");

  collection.cleanup();
  check(!present(collection, 1),
        "the host's cleanup still gets its own marked entity");
  const auto size_after = collection.get_entities().size();
  collection.cleanup();
  app->tick(1.f / 60.f);
  check(collection.get_entities().size() == size_after,
        "a second sweep and a tick after the end change nothing");

  ui_collection.cleanup();
  std::filesystem::remove(script);
  EntityHelper::set_default_collection(nullptr);
  printf("e2e_tick_cleanup_test: %d/%d checks passed\n", checks_passed,
         checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
