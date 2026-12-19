// LevelScope: ordered cleanup for a level switch inside one state.
//
// The order is the feature. GPU and cache release has to see the level's
// entities, borrowed references clear next, and only then do the entities
// die -- across every collection the world is split over, with app-owned
// entities untouched and no callback ever firing twice.
#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/core/level_scope.h>
#include <afterhours/src/plugins/app_states.h>
#include <afterhours/src/shutdown.h>

#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

using namespace afterhours;

static int tests_run = 0;
static int tests_passed = 0;

#define TEST(name)                                                             \
  static void test_##name();                                                   \
  struct Register_##name {                                                     \
    Register_##name() { register_test(#name, test_##name); }                   \
  } register_##name##_instance;                                                \
  static void test_##name()

struct TestEntry {
  const char *name;
  void (*fn)();
};
static std::vector<TestEntry> &test_registry() {
  static std::vector<TestEntry> r;
  return r;
}
static void register_test(const char *name, void (*fn)()) {
  test_registry().push_back({name, fn});
}
static void check(bool cond, const char *expr, const char *file, int line) {
  tests_run++;
  if (cond)
    tests_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (%s:%d)\n", expr, file, line);
}
#define CHECK(expr) check((expr), #expr, __FILE__, __LINE__)

struct Settings : BaseComponent {
  int volume = 0;
  Settings() = default;
  explicit Settings(int v) : volume(v) {}
};
struct Health : BaseComponent {
  int hp = 0;
  Health() = default;
  explicit Health(int h) : hp(h) {}
};
struct Marker : BaseComponent {};

// Logs its own destruction, which is how the tests see the destroy phase
// rather than inferring it from what's missing afterwards.
struct Tracked : BaseComponent {
  std::string label;
  std::vector<std::string> *log = nullptr;
  Tracked() = default;
  Tracked(std::string label_, std::vector<std::string> *log_)
      : label(std::move(label_)), log(log_) {}
  ~Tracked() override {
    if (log)
      log->push_back("destroy:" + label);
  }
};

static std::vector<EntityID> live_ids(const EntityCollection &ec) {
  std::vector<EntityID> out;
  for (const auto &sp : ec.get_entities())
    if (sp)
      out.push_back(sp->id);
  return out;
}

static bool in_main_list(const EntityCollection &ec, EntityID id) {
  for (const auto &sp : ec.get_entities())
    if (sp && sp->id == id)
      return true;
  return false;
}

// Release sees the whole level, references clear while entities still
// exist, and component destructors run last -- in both collections, for
// merged and pending entities alike. The pooled shells matter here: a
// component left on a pooled entity would destruct during some later
// load, long after its GPU data went away.
TEST(phases_run_in_order_across_collections) {
  EntityCollection world, ui;
  world.reserve_entities(8);
  ui.reserve_entities(4);
  world.add_index<Health>([](const Health &h) { return h.hp; });
  std::vector<std::string> log;

  Entity &settings = world.createPermanentEntity();
  settings.addComponent<Settings>(7);
  world.registerSingleton<Settings>(settings);
  Entity &app1 = world.createEntity();
  app1.addComponent<Health>(20);
  Entity &app_cleanup = world.createEntity();
  Entity &chrome = ui.createEntity();
  const EntityID settings_id = settings.id, app1_id = app1.id;
  const EntityID app_cleanup_id = app_cleanup.id, chrome_id = chrome.id;
  world.merge_entity_arrays();
  ui.merge_entity_arrays();
  app_cleanup.cleanup = true; // unrelated, and not this switch's business

  LevelScope park{"park", world, ui};
  CHECK(park.activate());
  Entity &terrain = world.createEntity();
  terrain.addComponent<Health>(10);
  terrain.addComponent<Tracked>("terrain", &log);
  Entity &tree = world.createEntity();
  tree.addComponent<Tracked>("tree", &log);
  Entity &hud = ui.createEntity();
  hud.addComponent<Tracked>("hud", &log);
  const EntityID terrain_id = terrain.id, hud_id = hud.id;
  const EntityHandle terrain_handle = world.handle_for(terrain);
  world.merge_entity_arrays();
  ui.merge_entity_arrays();

  park.deactivate();
  Entity &app2 = world.createEntity();
  const EntityID app2_id = app2.id;
  world.merge_entity_arrays();
  CHECK(park.activate());
  Entity &pending = world.createEntity(); // never merged by the load
  pending.addComponent<Tracked>("pending", &log);
  const EntityID pending_id = pending.id;

  CHECK((world.indexed<Health, int>(10).size() == 1));
  // Warm the membership cache, which holds shared_ptrs to level entities.
  CHECK(!world.membership_for(components::get_type_id<Tracked>()).empty());
  CHECK(park.entity_count() == 4);

  bool gpu_released = false;
  Entity *borrowed = &terrain;
  park.on_release_resources([&] {
    log.push_back("release:terrain");
    // The pending entity merged before this phase, so release code that
    // iterates the collection finds the whole level, components intact.
    CHECK(park.entity_count() == 4);
    CHECK(in_main_list(world, pending_id));
    CHECK(in_main_list(ui, hud_id));
    CHECK(world.getEntityForID(terrain_id)->has<Tracked>());
    gpu_released = true;
  });
  park.on_release_resources([&] {
    log.push_back("release:instanced");
    CHECK(!gpu_released); // newest first inside a phase
  });
  park.on_clear_references([&] {
    log.push_back("clear:grid");
    CHECK(borrowed == nullptr);
    CHECK(park.entity_count() == 4); // entities still exist here
  });
  park.on_clear_references([&] {
    log.push_back("clear:refs");
    CHECK(gpu_released);
    CHECK(borrowed != nullptr && borrowed->has<Tracked>());
    borrowed = nullptr;
  });

  const LevelScope::UnloadResult result = park.unload();
  CHECK(result.ran);
  CHECK(result.release_callbacks == 2);
  CHECK(result.reference_callbacks == 2);
  CHECK(result.callback_failures == 0);
  CHECK(result.entities_destroyed == 4);
  const std::vector<std::string> want = {
      "release:instanced", "release:terrain", "clear:refs", "clear:grid",
      "destroy:terrain",   "destroy:tree",    "destroy:pending",
      "destroy:hud"};
  CHECK(log == want);

  // Survivors keep their relative order, and the unrelated entity marked
  // for cleanup is still waiting for the ordinary sweep.
  CHECK((live_ids(world) ==
         std::vector<EntityID>{settings_id, app1_id, app_cleanup_id, app2_id}));
  CHECK((live_ids(ui) == std::vector<EntityID>{chrome_id}));
  CHECK(world.get_singleton_cmp<Settings>()->volume == 7);
  CHECK(!world.resolve(terrain_handle).valid());
  CHECK((world.indexed<Health, int>(10).empty()));
  CHECK((world.indexed<Health, int>(20).size() == 1));
  world.cleanup();
  CHECK(!world.getEntityForID(app_cleanup_id).valid());
}

// The switch sequence from the gap list. Park loads twice as two scopes,
// so the second Park can't inherit the first one's callbacks, and the
// app stays in Playing with its settings intact throughout.
TEST(park_gym_museum_park_inside_one_state) {
  enum class App { Menu, Playing };
  app_states::State<App> state{App::Playing};
  int transitions = 0;
  state.on_enter([&](App) { ++transitions; });
  state.on_exit([&](App) { ++transitions; });

  EntityCollection world, ui;
  Entity &settings = world.createPermanentEntity();
  settings.addComponent<Settings>(7);
  world.registerSingleton<Settings>(settings);
  Settings *settings_ptr = world.get_singleton_cmp<Settings>();
  Entity &chrome = ui.createEntity();
  const EntityID chrome_id = chrome.id;
  world.merge_entity_arrays();
  ui.merge_entity_arrays();

  const std::vector<std::string> levels = {"park", "gym", "museum", "park"};
  std::vector<int> releases(levels.size(), 0);
  std::vector<int> references(levels.size(), 0);
  std::vector<LevelScopeId> scope_ids;
  EntityHandle previous_world{}, previous_ui{};

  for (std::size_t i = 0; i < levels.size(); ++i) {
    LevelScope scope{levels[i], world, ui};
    scope_ids.push_back(scope.id());
    CHECK(scope.activate());
    Entity &level_world = world.createEntity();
    level_world.addComponent<Health>(static_cast<int>(i));
    Entity &level_ui = ui.createEntity();
    const EntityHandle world_handle = world.handle_for(level_world);
    const EntityHandle ui_handle = ui.handle_for(level_ui);
    world.merge_entity_arrays();
    ui.merge_entity_arrays();
    // Gameplay spawns belong to the level too, not just loader output.
    Entity &spawn = world.createEntity();
    (void)spawn;
    scope.on_release_resources([&, i] { ++releases[i]; });
    scope.on_clear_references([&, i] { ++references[i]; });
    CHECK(scope.entity_count() == 3);
    if (i > 0) {
      CHECK(!world.resolve(previous_world).valid());
      CHECK(!ui.resolve(previous_ui).valid());
    }
    world.get_singleton_cmp<Settings>()->volume = 10 + static_cast<int>(i);

    const LevelScope::UnloadResult result = scope.unload();
    CHECK(result.ran && result.entities_destroyed == 3);
    CHECK(!scope.unload().ran); // a spent scope runs nothing, ever
    CHECK(releases[i] == 1 && references[i] == 1);
    CHECK(state.is(App::Playing));
    CHECK(transitions == 0);
    CHECK(world.get_singleton_cmp<Settings>() == settings_ptr);
    CHECK(settings_ptr->volume == 10 + static_cast<int>(i));
    previous_world = world_handle;
    previous_ui = ui_handle;
  }

  CHECK(scope_ids[0] != scope_ids[3]);
  CHECK((releases == std::vector<int>{1, 1, 1, 1}));
  CHECK((references == std::vector<int>{1, 1, 1, 1}));
  CHECK(world.get_entities().size() == 1);
  CHECK((live_ids(ui) == std::vector<EntityID>{chrome_id}));
  CHECK(world.current_level_scope_id() == NO_LEVEL_SCOPE);
  CHECK(ui.current_level_scope_id() == NO_LEVEL_SCOPE);
  // States still work normally after all that switching inside one.
  CHECK(state.set(App::Menu));
  CHECK(transitions == 2);
}

// A load that stops halfway registered only what it finished building.
// Cancelling it runs those callbacks against the partial world and puts
// the level underneath back on top, untouched.
TEST(partial_load_cancels_and_restores_previous) {
  EntityCollection world, ui;
  Entity &settings = world.createPermanentEntity();
  settings.addComponent<Settings>(3);
  world.registerSingleton<Settings>(settings);
  world.merge_entity_arrays();

  LevelScope park{"park", world, ui};
  park.activate();
  Entity &park_world = world.createEntity();
  Entity &park_ui = ui.createEntity();
  const EntityID park_world_id = park_world.id, park_ui_id = park_ui.id;
  world.merge_entity_arrays();
  ui.merge_entity_arrays();
  Entity &park_spawn = world.createEntity(); // pending when Gym starts
  const EntityID park_spawn_id = park_spawn.id;
  int park_releases = 0;
  park.on_release_resources([&] { ++park_releases; });

  LevelScope gym{"gym", world, ui};
  gym.activate();
  CHECK(world.current_level_scope_id() == gym.id());
  Entity &gym_world = world.createEntity();
  Entity &gym_ui = ui.createEntity();
  const EntityHandle gym_world_handle = world.handle_for(gym_world);
  const EntityHandle gym_ui_handle = ui.handle_for(gym_ui);
  const EntityID gym_world_id = gym_world.id;
  int gym_releases = 0;
  gym.on_release_resources([&] {
    ++gym_releases;
    // Neither load merged, yet the partial world is visible here.
    CHECK(in_main_list(world, gym_world_id));
    CHECK(world.getEntityForID(park_world_id).valid());
  });
  // The loader gives up here: no merge, no second phase registered.
  const LevelScope::UnloadResult cancelled = gym.cancel();
  CHECK(cancelled.ran && cancelled.entities_destroyed == 2);
  CHECK(gym_releases == 1);
  CHECK(!world.resolve(gym_world_handle).valid());
  CHECK(!ui.resolve(gym_ui_handle).valid());

  CHECK(park_releases == 0);
  CHECK(world.getEntityForID(park_world_id).valid());
  CHECK(world.getEntityForID(park_spawn_id).valid());
  CHECK(ui.getEntityForID(park_ui_id).valid());
  CHECK(world.get_singleton_cmp<Settings>()->volume == 3);
  CHECK(world.current_level_scope_id() == park.id());
  CHECK(ui.current_level_scope_id() == park.id());
  Entity &after = world.createEntity();
  CHECK(after.level_scope_id == park.id());

  CHECK(park.unload().entities_destroyed == 4);
  CHECK(park_releases == 1);
  CHECK(world.get_entities().size() == 1);
}

// Permanent means app-owned, whenever it became permanent. Singletons on
// level entities deregister, and adopt/release cover the entities a
// stamp can't describe.
TEST(app_owned_entities_survive) {
  EntityCollection world, ui;
  Entity &preexisting = world.createEntity();
  const EntityHandle preexisting_handle = world.handle_for(preexisting);
  world.merge_entity_arrays();

  LevelScope scope{"park", world, ui};
  scope.activate();
  Entity &settings = world.createPermanentEntity();
  settings.addComponent<Settings>(9);
  world.registerSingleton<Settings>(settings);
  CHECK(settings.level_scope_id == NO_LEVEL_SCOPE);

  // The UI root takes exactly this path: created ordinarily, then made
  // permanent by hand.
  Entity &root = ui.createEntity();
  ui.permanent_ids.insert(root.id);
  const EntityID root_id = root.id;

  Entity &level_singleton = world.createEntity();
  level_singleton.addComponent<Marker>();
  world.registerSingleton<Marker>(level_singleton);
  Entity &kept = world.createEntity();
  const EntityID kept_id = kept.id;
  CHECK(scope.release(kept));
  CHECK(!scope.release(kept)); // no longer this load's to release
  CHECK(scope.adopt(preexisting));
  Entity &level = world.createEntity();
  const EntityHandle level_handle = world.handle_for(level);
  world.merge_entity_arrays();
  ui.merge_entity_arrays();

  CHECK(scope.unload().entities_destroyed == 3);
  CHECK(world.get_singleton_cmp<Settings>()->volume == 9);
  CHECK(!world.has_singleton<Marker>());
  CHECK(ui.getEntityForID(root_id).valid());
  CHECK(root.level_scope_id == NO_LEVEL_SCOPE);
  CHECK(world.getEntityForID(kept_id).valid());
  CHECK(!world.resolve(preexisting_handle).valid());
  CHECK(!world.resolve(level_handle).valid());
}

// The name-only constructor captures the default collection, which keeps
// single-collection games to one line. Collections nobody tracked never
// stamp anything, and one tracked mid-load joins from that point on.
TEST(default_untracked_and_late_collections) {
  EntityCollection defaulted, untracked, late;
  EntityHelper::set_default_collection(&defaulted);
  LevelScope scope{"park"};
  EntityHelper::set_default_collection(nullptr);
  scope.activate();

  Entity &in_default = defaulted.createEntity();
  const EntityHandle default_handle = defaulted.handle_for(in_default);
  Entity &elsewhere = untracked.createEntity();
  CHECK(in_default.level_scope_id == scope.id());
  CHECK(elsewhere.level_scope_id == NO_LEVEL_SCOPE);

  Entity &before_track = late.createEntity();
  const EntityID before_id = before_track.id;
  CHECK(scope.track(late));
  CHECK(scope.track(late)); // tracking twice doesn't sweep twice
  Entity &after_track = late.createEntity();
  const EntityHandle late_handle = late.handle_for(after_track);
  CHECK(after_track.level_scope_id == scope.id());
  CHECK(scope.entity_count() == 2);

  CHECK(scope.unload().entities_destroyed == 2);
  CHECK(!defaulted.resolve(default_handle).valid());
  CHECK(!late.resolve(late_handle).valid());
  CHECK(untracked.getEntityForID(elsewhere.id).valid());
  CHECK(late.getEntityForID(before_id).valid());
}

// Scopes stack per collection, so suspending, reactivating, and even
// unloading the one underneath leave the others exactly where they were.
TEST(scopes_stack_and_unload_out_of_order) {
  EntityCollection world, ui;
  LevelScope level{"level", world, ui};
  LevelScope overlay{"overlay", world, ui};

  level.activate();
  Entity &a1 = world.createEntity();
  overlay.activate();
  Entity &b1 = ui.createEntity();
  const EntityHandle b1_handle = ui.handle_for(b1);
  overlay.deactivate();
  Entity &a2 = world.createEntity();
  CHECK(a2.level_scope_id == level.id());
  overlay.activate();
  Entity &b2 = world.createEntity();
  const EntityHandle b2_handle = world.handle_for(b2);
  world.merge_entity_arrays();
  ui.merge_entity_arrays();
  const EntityHandle a1_handle = world.handle_for(a1);

  CHECK(level.unload().entities_destroyed == 2);
  CHECK(!world.resolve(a1_handle).valid());
  CHECK(world.resolve(b2_handle).valid());
  CHECK(ui.resolve(b1_handle).valid());
  CHECK(world.current_level_scope_id() == overlay.id());
  Entity &b3 = world.createEntity();
  CHECK(b3.level_scope_id == overlay.id());
  CHECK(overlay.unload().entities_destroyed == 3);
  CHECK(world.get_entities().empty() && ui.get_entities().empty());
}

// One cache throwing shouldn't leak the rest of the level, and a
// callback can't extend the cleanup it's running inside.
TEST(failing_and_reentrant_callbacks) {
  EntityCollection world;
  LevelScope scope{"park", world};
  scope.activate();
  Entity &level = world.createEntity();
  const EntityHandle level_handle = world.handle_for(level);
  world.merge_entity_arrays();
  CHECK(!scope.on_release_resources({}));

  int normal = 0, references = 0;
  bool recursive_ran = true, late_registration = true;
  EntityID spawned_id = -1;
  scope.on_release_resources([&] { ++normal; });
  scope.on_release_resources(
      [] { throw std::runtime_error("cache already gone"); });
  scope.on_release_resources([&] {
    recursive_ran = scope.unload().ran;
    late_registration = scope.on_clear_references([] {});
    Entity &spawned = world.createEntity();
    spawned_id = spawned.id;
    CHECK(spawned.level_scope_id == NO_LEVEL_SCOPE);
  });
  scope.on_clear_references([&] { ++references; });

  const LevelScope::UnloadResult result = scope.unload();
  CHECK(result.ran);
  CHECK(result.release_callbacks == 3);
  CHECK(result.callback_failures == 1);
  CHECK(result.entities_destroyed == 1);
  CHECK(normal == 1 && references == 1);
  CHECK(!recursive_ran && !late_registration);
  CHECK(!world.resolve(level_handle).valid());
  CHECK(world.getEntityForID(spawned_id).valid());

  CHECK(scope.unloaded());
  CHECK(!scope.activate());
  CHECK(!scope.track(world));
  CHECK(!scope.on_release_resources([] {}));
  Entity &other = world.createEntity();
  CHECK(!scope.adopt(other));
  CHECK(scope.entity_count() == 0);
}

// Recycled shells carry no stamp from their previous life, and a moved
// scope keeps the identity its collections already used.
TEST(recycle_and_move) {
  EntityCollection world;
  world.reserve_entities(4);
  std::vector<std::string> log;
  LevelScope original{"park", world};
  original.activate();
  Entity &level = world.createEntity();
  level.addComponent<Tracked>("level", &log);
  const LevelScopeId id = original.id();
  LevelScope scope{std::move(original)};
  CHECK(scope.id() == id);
  CHECK(original.unloaded());
  CHECK(!original.unload().ran);
  CHECK(scope.unload().entities_destroyed == 1);
  CHECK((log == std::vector<std::string>{"destroy:level"}));

  Entity &reused = world.createEntity();
  CHECK(reused.level_scope_id == NO_LEVEL_SCOPE);
  CHECK(!reused.has<Tracked>());
}

// Destruction runs no callbacks, because a scope member can outlive the
// graphics backend shutdown() already killed. It does leave the
// collections clean, though.
TEST(destructor_only_deactivates) {
  EntityCollection world;
  int callbacks = 0;
  EntityID level_id = -1;
  {
    LevelScope scope{"abandoned", world};
    scope.activate();
    level_id = world.createEntity().id;
    scope.on_release_resources([&] { ++callbacks; });
  }
  CHECK(callbacks == 0);
  CHECK(world.current_level_scope_id() == NO_LEVEL_SCOPE);
  CHECK(world.getEntityForID(level_id).valid());
  Entity &next = world.createEntity();
  CHECK(next.level_scope_id == NO_LEVEL_SCOPE);
}

// Deleting everything ends every level with it. A scope that was active
// across a session reset must not stamp the new session, and its late
// unload still spends its callbacks exactly once.
TEST(session_reset_clears_the_stack) {
  EntityCollection world;
  LevelScope scope{"park", world};
  scope.activate();
  world.createEntity();
  int callbacks = 0;
  scope.on_release_resources([&] { ++callbacks; });

  world.reset_for_new_session();
  CHECK(world.current_level_scope_id() == NO_LEVEL_SCOPE);
  Entity &fresh = world.createEntity();
  const EntityID fresh_id = fresh.id;
  CHECK(fresh.level_scope_id == NO_LEVEL_SCOPE);

  const LevelScope::UnloadResult result = scope.unload();
  CHECK(result.ran && result.entities_destroyed == 0);
  CHECK(callbacks == 1);
  CHECK(world.getEntityForID(fresh_id).valid());
}

// shutdown() keeps its own contract: every entity goes, including
// permanent and scoped ones, and a second call does nothing. The scope
// left active across it doesn't stamp anything afterwards.
TEST(shutdown_still_deletes_everything) {
  EntityCollection world;
  EntityHelper::set_default_collection(&world);
  Entity &settings = world.createPermanentEntity();
  settings.addComponent<Settings>(1);
  world.registerSingleton<Settings>(settings);
  LevelScope scope{"park", world};
  scope.activate();
  world.createEntity();
  world.merge_entity_arrays();
  world.createEntity(); // pending at shutdown

  afterhours::shutdown();
  CHECK(world.get_entities().empty() && world.get_temp().empty());
  CHECK(!world.has_singleton<Settings>());
  CHECK(world.current_level_scope_id() == NO_LEVEL_SCOPE);
  afterhours::shutdown();
  Entity &after = world.createEntity();
  CHECK(after.level_scope_id == NO_LEVEL_SCOPE);
  EntityHelper::set_default_collection(nullptr);
}

int main() {
  printf("Running level scope tests...\n\n");
  for (const auto &entry : test_registry()) {
    printf("  %s\n", entry.name);
    entry.fn();
  }
  printf("\n%d/%d tests passed.\n", tests_passed, tests_run);
  if (tests_passed != tests_run) {
    printf("SOME TESTS FAILED!\n");
    return 1;
  }
  printf("ALL TESTS PASSED.\n");
  return 0;
}
