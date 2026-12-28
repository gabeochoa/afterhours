#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>

#include <cstdio>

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

static EntityCollection &singleton_default() {
  return EntityHelper::get().default_collection;
}

static bool bound_to(EntityCollection &c) {
  return &EntityHelper::get_default_collection() == &c;
}

static int early_return(EntityCollection &c) {
  EntityHelper::ScopedCollection scope(c);
  CHECK(bound_to(c));
  return 42;
}

int main() {
  CHECK(bound_to(singleton_default()));

  EntityCollection a, b;
  {
    EntityHelper::ScopedCollection outer(a);
    CHECK(bound_to(a));
    {
      EntityHelper::ScopedCollection inner(b);
      CHECK(bound_to(b));
    }
    CHECK(bound_to(a));
  }
  CHECK(bound_to(singleton_default()));

  EntityHelper::set_default_collection(&a);
  {
    auto scope = EntityHelper::ScopedCollection::use_default();
    CHECK(bound_to(singleton_default()));
  }
  CHECK(bound_to(a));
  EntityHelper::set_default_collection(nullptr);
  CHECK(bound_to(singleton_default()));

  try {
    EntityHelper::ScopedCollection scope(a);
    CHECK(bound_to(a));
    throw 1;
  } catch (int) {
  }
  CHECK(bound_to(singleton_default()));

  CHECK(early_return(b) == 42);
  CHECK(bound_to(singleton_default()));

  // The UI root is deliberately shared: it lives in the UI collection and
  // is also added to the default collection so screen systems can find it.
  // Each collection needs its own slot for that entity. WM's headless
  // harness found the old single-slot assumption by clearing both
  // collections, recreating the root, and watching the smaller default
  // table reject the UI table's slot 30.
  {
    EntityCollection ui, fallback;
    for (int resolution = 0; resolution < 2; ++resolution) {
      // A realistic first screen leaves the UI table much larger than the
      // default one, which is what makes the shared slot out of range.
      for (int i = 0; i < 31; ++i)
        ui.createEntity();
      Entity &root = ui.createPermanentEntity();
      const EntityID root_id = root.id;
      fallback.temp_entities.push_back(ui.temp_entities.back());
      fallback.permanent_ids.insert(root_id);
      fallback.createPermanentEntity();

      ui.merge_entity_arrays();
      fallback.merge_entity_arrays();
      CHECK(ui.getEntityForID(root_id).valid());
      CHECK(fallback.getEntityForID(root_id).valid());
      CHECK(!ui.handle_for(root).is_invalid());
      CHECK(!fallback.handle_for(root).is_invalid());

      for (const auto &e : fallback.get_entities())
        e->cleanup = true;
      fallback.cleanup();
      // Cleaning the alias mustn't lose the owner's identity for the root.
      CHECK(ui.getEntityForID(root_id).valid());
      CHECK(!ui.handle_for(root).is_invalid());
      for (const auto &e : ui.get_entities())
        e->cleanup = true;
      ui.cleanup();
      CHECK(ui.get_entities().empty());
      CHECK(fallback.get_entities().empty());
    }

    // IDs freed by either collection mustn't be handed to both.
    Entity &one = ui.createEntity();
    Entity &two = fallback.createEntity();
    CHECK(one.id != two.id);
  }

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}
