#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>

#include <afterhours/ah.h>

#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace afterhours;

static int tests_run = 0;
static int tests_passed = 0;
static void check(bool cond, const char *expr, int line) {
  tests_run++;
  if (cond)
    tests_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(expr) check((expr), #expr, __LINE__)

static std::string join(const std::vector<std::string> &events) {
  std::string out;
  for (const auto &e : events) {
    if (!out.empty()) out += " ";
    out += e;
  }
  return out;
}

struct Named : BaseComponent {
  std::string name;
  Named() = default;
  explicit Named(std::string n) : name(std::move(n)) {}
};

// Records its callbacks, and how many entities it could see while they ran.
struct Recorder : System<> {
  std::string label;
  std::vector<std::string> *events;
  int runs = 0;
  Recorder(std::string l, std::vector<std::string> &e)
      : label(std::move(l)), events(&e) {}
  void on_session_dispose(std::uint64_t gen) override {
    events->push_back("dispose:" + label + "@" + std::to_string(gen) + "/" +
                      std::to_string(EntityHelper::get_entities().size()));
  }
  void on_session_reset(std::uint64_t gen) override {
    events->push_back("reset:" + label + "@" + std::to_string(gen));
  }
  void once(float) override { ++runs; }
};

// The latch shape from the games: a system that loads once and then trusts a
// bool forever. Reset is the only thing that clears it.
struct Loader : System<> {
  bool loaded = false;
  int loads = 0;
  void once(float) override {
    if (loaded) return;
    loaded = true;
    ++loads;
  }
  void on_session_reset(std::uint64_t) override { loaded = false; }
};

// The same latch with no hooks, to pin that not opting in changes nothing.
struct DeafLoader : System<> {
  bool loaded = false;
  int loads = 0;
  int runs = 0;
  void once(float) override {
    ++runs;
    if (loaded) return;
    loaded = true;
    ++loads;
  }
};

// A bounded cache keyed by entity id. Ids restart at zero for a new session,
// so an uncleared cache hands the new session the old one's answers.
struct NameCache : System<Named> {
  static constexpr std::size_t cap = 2;
  std::map<EntityID, std::string> cache;
  std::vector<std::string> served;
  void for_each_with(Entity &e, Named &n, float) override {
    auto it = cache.find(e.id);
    if (it == cache.end()) {
      if (cache.size() >= cap) cache.erase(cache.begin());
      it = cache.emplace(e.id, n.name).first;
    }
    served.push_back(it->second);
  }
  void on_session_dispose(std::uint64_t) override { cache.clear(); }
};

int main() {
  // The first tick adopts the session without firing: registered systems
  // are fresh. Later ticks in the same session fire nothing either.
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    std::vector<std::string> events;
    SystemManager sm;
    world.reset_for_new_session();
    sm.register_update_system(std::make_unique<Recorder>("a", events));
    sm.tick(world.get_entities_for_mod(), 0.016f);
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(events.empty());
    CHECK(sm.session_generation() == world.session_generation());
    CHECK(!sm.sync_session());
    CHECK(events.empty());
  }

  // Registration order is the order the game registered in, not stage
  // order: these go in render, update, fixed, and the callbacks say so.
  // Dispose is reverse, reset is forward, and both finish before any
  // system runs in the call that noticed the transition.
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    world.reset_for_new_session();
    const std::uint64_t gen = world.session_generation();
    std::vector<std::string> events;
    SystemManager sm;
    auto draw = std::make_unique<Recorder>("draw", events);
    auto play = std::make_unique<Recorder>("play", events);
    auto phys = std::make_unique<Recorder>("phys", events);
    Recorder *play_raw = play.get();
    sm.register_render_system(std::move(draw));
    sm.register_update_system(std::move(play));
    sm.register_fixed_update_system(std::move(phys));
    world.createEntity().addComponent<Named>("old");
    world.merge_entity_arrays();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(play_raw->runs == 1);

    world.reset_for_new_session();
    // fixed_tick() on its own is a driver entry point, so it notices the
    // transition without run() being involved. The automatic dispose sees
    // zero entities: the collection already deleted the old world.
    sm.fixed_tick(world.get_entities_for_mod(), 0.016f);
    const std::string g = std::to_string(gen);
    const std::string g1 = std::to_string(gen + 1);
    CHECK(join(events) == "dispose:phys@" + g + "/0 dispose:play@" + g +
                              "/0 dispose:draw@" + g + "/0 reset:draw@" + g1 +
                              " reset:play@" + g1 + " reset:phys@" + g1);
    CHECK(sm.session_generation() == gen + 1);

    // A second reset with nothing in between still fires exactly one pair.
    events.clear();
    world.reset_for_new_session();
    world.reset_for_new_session();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(events.size() == 6);
    CHECK(events.front() == "dispose:phys@" + g1 + "/0");
    CHECK(events.back() == "reset:phys@" + std::to_string(gen + 3));
  }

  // Callbacks run before the systems in the call that noticed, which is
  // what makes a cleared latch useful rather than one frame late.
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    SystemManager sm;
    auto loader = std::make_unique<Loader>();
    auto deaf = std::make_unique<DeafLoader>();
    Loader *loader_raw = loader.get();
    DeafLoader *deaf_raw = deaf.get();
    sm.register_update_system(std::move(loader));
    sm.register_update_system(std::move(deaf));
    sm.tick(world.get_entities_for_mod(), 0.016f);
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(loader_raw->loads == 1 && deaf_raw->loads == 1);
    world.reset_for_new_session();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(loader_raw->loads == 2);
    // Not opting in behaves exactly as it did before: still latched, and
    // it ran on every tick.
    CHECK(deaf_raw->loads == 1 && deaf_raw->runs == 3);
  }

  // A bounded cache keyed by recycled ids.
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    world.reset_for_new_session();
    SystemManager sm;
    auto cache = std::make_unique<NameCache>();
    NameCache *cache_raw = cache.get();
    sm.register_update_system(std::move(cache));
    for (const char *n : {"soup", "salad", "stew"})
      world.createEntity().addComponent<Named>(n);
    world.merge_entity_arrays();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(cache_raw->cache.size() == NameCache::cap);
    CHECK(join(cache_raw->served) == "soup salad stew");

    world.reset_for_new_session();
    world.createEntity().addComponent<Named>("toast"); // id 0 again
    world.merge_entity_arrays();
    cache_raw->served.clear();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(join(cache_raw->served) == "toast");
    CHECK(cache_raw->cache.size() == 1);
  }

  // Disabled groups still take part in a transition: the latch would
  // otherwise be stale when the group comes back.
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    std::vector<std::string> events;
    SystemManager sm;
    auto loader = std::make_unique<Loader>();
    Loader *loader_raw = loader.get();
    sm.register_update_system(std::move(loader), "audio");
    auto rec = std::make_unique<Recorder>("muted", events);
    sm.register_update_system(std::move(rec), "audio");
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(loader_raw->loads == 1);
    sm.set_group_enabled("audio", false);
    world.reset_for_new_session();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(events.size() == 2);
    CHECK(loader_raw->loads == 1); // disabled, so it did not run
    sm.set_group_enabled("audio", true);
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(loader_raw->loads == 2);
  }

  // Group scoping inside a live session, and an already-disposed group is
  // not disposed again when the session does turn over.
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    world.reset_for_new_session();
    const std::uint64_t gen = world.session_generation();
    const std::string g = std::to_string(gen);
    std::vector<std::string> events;
    SystemManager sm;
    sm.register_update_system(std::make_unique<Recorder>("a1", events), "audio");
    sm.register_update_system(std::make_unique<Recorder>("free", events));
    sm.register_update_system(std::make_unique<Recorder>("a2", events), "audio");
    sm.tick(world.get_entities_for_mod(), 0.016f);

    sm.dispose_session_group("audio");
    CHECK(join(events) == "dispose:a2@" + g + "/0 dispose:a1@" + g + "/0");
    events.clear();
    sm.dispose_session_group("audio"); // idempotent
    CHECK(events.empty());
    sm.reset_session_group("audio");
    CHECK(join(events) == "reset:a1@" + g + " reset:a2@" + g);
    events.clear();

    // Disposed and not reset this time, so the transition resets it
    // without a second dispose, while the ungrouped system gets both.
    sm.dispose_session_group("audio");
    events.clear();
    world.reset_for_new_session();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    const std::string g1 = std::to_string(gen + 1);
    CHECK(join(events) == "dispose:free@" + g + "/0 reset:a1@" + g1 +
                              " reset:free@" + g1 + " reset:a2@" + g1);

    // An empty group name means the ungrouped systems.
    events.clear();
    sm.dispose_session_group("");
    CHECK(join(events) == "dispose:free@" + g1 + "/0");
    sm.reset_session_group("no-such-group");
    CHECK(events.size() == 1);
  }

  // The explicit order: dispose while the old world is still live, reset
  // the collection, sync before rebuilding. Sync fires reset only.
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    world.reset_for_new_session();
    const std::uint64_t gen = world.session_generation();
    std::vector<std::string> events;
    SystemManager sm;
    sm.register_update_system(std::make_unique<Recorder>("a", events));
    sm.register_update_system(std::make_unique<Recorder>("b", events));
    world.createEntity().addComponent<Named>("old");
    world.createEntity().addComponent<Named>("older");
    world.merge_entity_arrays();
    sm.tick(world.get_entities_for_mod(), 0.016f);

    sm.dispose_session();
    const std::string g = std::to_string(gen);
    CHECK(join(events) == "dispose:b@" + g + "/2 dispose:a@" + g + "/2");
    sm.dispose_session();
    CHECK(events.size() == 2);
    world.reset_for_new_session();
    CHECK(sm.sync_session());
    const std::string g1 = std::to_string(gen + 1);
    CHECK(join(events) == "dispose:b@" + g + "/2 dispose:a@" + g +
                              "/2 reset:a@" + g1 + " reset:b@" + g1);
    CHECK(!sm.sync_session());
    CHECK(events.size() == 4);
  }

  // A system that resets the session while it runs does not get callbacks
  // between systems, or between update and render inside the same run().
  // They land at the next top-level call.
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    world.reset_for_new_session();
    std::vector<std::string> events;
    SystemManager sm;
    struct Resetter : System<> {
      EntityCollection *world;
      std::vector<std::string> *events;
      bool armed = false;
      void once(float) override {
        if (!armed) return;
        armed = false;
        world->reset_for_new_session();
        events->push_back("reset-the-world");
      }
      void on_session_reset(std::uint64_t) override {
        events->push_back("resetter-reset");
      }
    };
    auto resetter = std::make_unique<Resetter>();
    Resetter *resetter_raw = resetter.get();
    resetter->world = &world;
    resetter->events = &events;
    sm.register_update_system(std::move(resetter));
    sm.register_update_system(std::make_unique<Recorder>("later", events));
    sm.register_render_system(std::make_unique<Recorder>("draw", events));
    sm.run(0.016f);
    CHECK(events.empty());
    resetter_raw->armed = true;
    sm.run(0.016f);
    CHECK(join(events) == "reset-the-world");
    sm.run(0.016f);
    CHECK(join(events).find("resetter-reset") != std::string::npos);
    CHECK(events.size() == 1 + 2 + 3); // two disposes, three resets
  }

  // fixed_tick_all is one call however many fixed ticks it runs.
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    std::vector<std::string> events;
    SystemManager sm;
    struct FixedResetter : System<> {
      EntityCollection *world;
      std::vector<std::string> *events;
      bool armed = false;
      int ticks = 0;
      void once(float) override {
        ++ticks;
        if (armed && ticks == 1) {
          armed = false;
          world->reset_for_new_session();
        }
      }
      void on_session_reset(std::uint64_t) override {
        events->push_back("reset");
      }
    };
    auto sys = std::make_unique<FixedResetter>();
    FixedResetter *raw = sys.get();
    sys->world = &world;
    sys->events = &events;
    sm.register_fixed_update_system(std::move(sys));
    sm.fixed_tick_rate = 0.25f;
    sm.fixed_tick_all(world.get_entities_for_mod(), 0.25f);
    raw->ticks = 0;
    raw->armed = true;
    sm.fixed_tick_all(world.get_entities_for_mod(), 1.f);
    CHECK(raw->ticks == 4);
    CHECK(events.empty());
    sm.fixed_tick_all(world.get_entities_for_mod(), 0.25f);
    CHECK(events.size() == 1);
  }

  // Two collections can sit at the same generation. Rebinding the manager
  // from one to the other is still a new session for its systems.
  {
    EntityCollection a, b;
    a.reset_for_new_session();
    b.reset_for_new_session();
    CHECK(a.session_generation() == b.session_generation());
    std::vector<std::string> events;
    SystemManager sm;
    sm.register_update_system(std::make_unique<Recorder>("x", events));
    {
      EntityHelper::ScopedCollection bind(a);
      sm.tick(a.get_entities_for_mod(), 0.016f);
    }
    CHECK(events.empty());
    {
      EntityHelper::ScopedCollection bind(b);
      sm.tick(b.get_entities_for_mod(), 0.016f);
      CHECK(events.size() == 2);
      sm.tick(b.get_entities_for_mod(), 0.016f);
      CHECK(events.size() == 2);
    }
    // The explicit spelling names the collection, for a driver that owns
    // one and has not bound it.
    CHECK(sm.sync_session(a));
    CHECK(events.size() == 4);
    CHECK(!sm.sync_session(a));
  }

  // Render on its own is an entry point too, and a render-only manager
  // reading a stale cache is the same bug as an update one.
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    std::vector<std::string> events;
    SystemManager sm;
    sm.register_render_system(std::make_unique<Recorder>("draw", events));
    sm.render(world.get_entities_for_mod(), 0.016f);
    world.reset_for_new_session();
    sm.render(world.get_entities_for_mod(), 0.016f);
    CHECK(events.size() == 2);
  }

  // A callback may register another system. The transition under way
  // leaves the fresh system alone, and the next one includes it.
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    std::vector<std::string> events;
    SystemManager sm;
    struct Spawner : System<> {
      SystemManager *sm;
      std::vector<std::string> *events;
      bool spawned = false;
      void on_session_reset(std::uint64_t) override {
        if (spawned) return;
        spawned = true;
        sm->register_update_system(std::make_unique<Recorder>("new", *events));
      }
    };
    auto spawner = std::make_unique<Spawner>();
    spawner->sm = &sm;
    spawner->events = &events;
    sm.register_update_system(std::move(spawner));
    sm.tick(world.get_entities_for_mod(), 0.016f);
    world.reset_for_new_session();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(events.empty());
    world.reset_for_new_session();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(events.size() == 2);
  }

  // An empty manager does not adopt anything, so systems registered later
  // still start fresh rather than inheriting an old baseline.
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    SystemManager sm;
    sm.tick(world.get_entities_for_mod(), 0.016f);
    sm.dispose_session();
    world.reset_for_new_session();
    std::vector<std::string> events;
    sm.register_update_system(std::make_unique<Recorder>("late", events));
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(events.empty());
    // Callback systems take part in the order and ignore the hooks.
    int calls = 0;
    sm.register_update_system([&](float) { ++calls; });
    world.reset_for_new_session();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(events.size() == 2 && calls == 1);
  }


  // The stage vectors are public. Clearing one must not leave the manager
  // calling into a deleted system, and a directly-pushed system still
  // takes part once the manager notices it.
  {
    EntityCollection world;
    EntityHelper::ScopedCollection bind(world);
    std::vector<std::string> events;
    SystemManager sm;
    sm.register_update_system(std::make_unique<Recorder>("gone", events));
    sm.tick(world.get_entities_for_mod(), 0.016f);
    sm.update_systems_.clear();
    world.reset_for_new_session();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(events.empty());

    sm.update_systems_.push_back(std::make_unique<Recorder>("direct", events));
    sm.tick(world.get_entities_for_mod(), 0.016f);
    world.reset_for_new_session();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(events.size() == 2);
    CHECK(events[0].rfind("dispose:direct@", 0) == 0);
  }

  printf("%d/%d checks passed\n", tests_passed, tests_run);
  return tests_passed == tests_run ? 0 : 1;
}
