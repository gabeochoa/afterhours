// Pharmasea mig-M10: a button inside a UI ScopedCollection must be able to
// start the game without deleting the UI.

#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY
#include <fmt/format.h>
#include <afterhours/ah.h>
#include <afterhours/src/plugins/ui/context.h>

#include <cstdio>
#include <stdexcept>
#include <string>

using namespace afterhours;
static int run = 0, passed = 0;
static void check(bool c, const char *e, int l) {
  run++;
  if (c) passed++; else fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check((e), #e, __LINE__)

struct Resolution : BaseComponent { int width = 1280; };
struct GameState : BaseComponent { int players = 0; };

static Entity &singleton(EntityCollection &coll) {
  Entity &e = coll.createPermanentEntity();
  e.addComponent<Resolution>();
  coll.registerSingleton<Resolution>(e);
  coll.merge_entity_arrays();
  return e;
}

int main() {
  EntityHelper::get_default_collection().delete_all_entities(true);
  EntityCollection &game = EntityHelper::get_default_collection();
  Entity &old_world = game.createEntity();
  old_world.addComponent<GameState>().players = 2;
  game.merge_entity_arrays();
  const EntityID old_id = old_world.id;

  EntityCollection ui;
  singleton(ui);
  ui::UIContext<ui::DefaultAction> ctx;
  bool started = false;
  {
    EntityHelper::ScopedCollection scope(ui);
    CHECK(EntityHelper::scoped_collection_depth() == 1);
    CHECK(&EntityHelper::get_default_collection() == &ui);
    // if (imm::button(...)) -- the click itself is not the hazard; what a
    // game naturally writes in the branch is.
    CHECK(ctx.defer_outside_scope([&] {
      CHECK(&EntityHelper::get_default_collection() == &game);
      EntityHelper::delete_all_entities(true); // Server::start()
      Entity &fresh = EntityHelper::createEntity();
      fresh.addComponent<GameState>().players = 4;
      EntityHelper::merge_entity_arrays();
      started = true;
    }));
    CHECK(!started); // not while the UI frame is still standing
    CHECK(ui.has_singleton<Resolution>());
    CHECK(game.getEntityForID(old_id).has_value());
  }
  CHECK(started);
  CHECK(EntityHelper::scoped_collection_depth() == 0);
  CHECK(ui.has_singleton<Resolution>()); // RunAutoLayout still has its size
  CHECK(!game.getEntityForID(old_id).has_value());
  CHECK(game.get_entities().size() == 1);
  CHECK(game.get_entities()[0]->get<GameState>().players == 4);

  // The crash shape, on a sacrificial collection: the same static call
  // inline really does take the scoped singletons, and now says so.
  EntityCollection sacrificial;
  singleton(sacrificial);
  {
    EntityHelper::ScopedCollection scope(sacrificial);
    EntityHelper::delete_all_entities(true);
    CHECK(!sacrificial.has_singleton<Resolution>());
  }
  CHECK(game.get_entities().size() == 1);

  // Nested scopes exit one at a time: an inner action sees the outer
  // collection, not the game and not the inner one.
  EntityCollection outer, inner;
  std::string order;
  {
    EntityHelper::ScopedCollection a(outer);
    EntityHelper::after_current_scope([&] {
      order += &EntityHelper::get_default_collection() == &game ? "game " : "? ";
    });
    {
      EntityHelper::ScopedCollection b(inner);
      CHECK(EntityHelper::scoped_collection_depth() == 2);
      EntityHelper::after_current_scope([&] {
        order += &EntityHelper::get_default_collection() == &outer ? "outer " : "? ";
      });
      EntityHelper::after_current_scope(
          [] { throw std::runtime_error("action failed"); });
      EntityHelper::after_current_scope([&] { order += "survived "; });
    }
    CHECK(order == "outer survived ");
  }
  CHECK(order == "outer survived game ");

  // No scope, no queue.
  bool now = false;
  CHECK(!EntityHelper::after_current_scope([&] { now = true; }));
  CHECK(now);

  game.delete_all_entities(true);
  printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
