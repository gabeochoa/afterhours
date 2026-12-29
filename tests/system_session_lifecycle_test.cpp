#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>
#include <fmt/ranges.h>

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
  return fmt::format("{}", fmt::join(events, " "));
}

struct Named : BaseComponent {
  std::string name;
  Named() = default;
  explicit Named(std::string n) : name(std::move(n)) {}
};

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
    sm.fixed_tick(world.get_entities_for_mod(), 0.016f);
    const std::string g = std::to_string(gen);
    const std::string g1 = std::to_string(gen + 1);
    CHECK(join(events) == "dispose:phys@" + g + "/0 dispose:play@" + g +
                              "/0 dispose:draw@" + g + "/0 reset:draw@" + g1 +
                              " reset:play@" + g1 + " reset:phys@" + g1);
    CHECK(sm.session_generation() == gen + 1);

    events.clear();
    world.reset_for_new_session();
    world.reset_for_new_session();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(events.size() == 6);
    CHECK(events.front() == "dispose:phys@" + g1 + "/0");
    CHECK(events.back() == "reset:phys@" + std::to_string(gen + 3));
  }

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
    CHECK(deaf_raw->loads == 1 && deaf_raw->runs == 3);
  }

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
    world.createEntity().addComponent<Named>("toast");
    world.merge_entity_arrays();
    cache_raw->served.clear();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(join(cache_raw->served) == "toast");
    CHECK(cache_raw->cache.size() == 1);
  }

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
    CHECK(loader_raw->loads == 1);
    sm.set_group_enabled("audio", true);
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(loader_raw->loads == 2);
  }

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
    sm.dispose_session_group("audio");
    CHECK(events.empty());
    sm.reset_session_group("audio");
    CHECK(join(events) == "reset:a1@" + g + " reset:a2@" + g);
    events.clear();

    sm.dispose_session_group("audio");
    events.clear();
    world.reset_for_new_session();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    const std::string g1 = std::to_string(gen + 1);
    CHECK(join(events) == "dispose:free@" + g + "/0 reset:a1@" + g1 +
                              " reset:free@" + g1 + " reset:a2@" + g1);

    events.clear();
    sm.dispose_session_group("");
    CHECK(join(events) == "dispose:free@" + g1 + "/0");
    sm.reset_session_group("no-such-group");
    CHECK(events.size() == 1);
  }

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
    CHECK(events.size() == 1 + 2 + 3);
  }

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
    CHECK(sm.sync_session(a));
    CHECK(events.size() == 4);
    CHECK(!sm.sync_session(a));
  }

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
    int calls = 0;
    sm.register_update_system([&](float) { ++calls; });
    world.reset_for_new_session();
    sm.tick(world.get_entities_for_mod(), 0.016f);
    CHECK(events.size() == 2 && calls == 1);
  }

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
