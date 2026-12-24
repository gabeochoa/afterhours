// core_hygiene_test.cpp
// The small core things toss filed, one block each. Two of them turned out
// to be bugs rather than ergonomics: Not<T> filtered nothing (the system
// checked the component list Not had already been removed from), and an
// EntityQuery errored about pending entities it could never have matched.
// Both were red against main before the fix -- Not visited 2 of 2, and a
// query for A warned about a temp entity holding only B.
//
// ecs.h is the only core include here on purpose, because CachedSingleton
// not being in it was one of the items.

#include <cstdio>
#include <string>
#include <vector>

#include <sys/wait.h>
#include <unistd.h>

#include <afterhours/src/ecs.h>
#include <afterhours/src/plugins/lambda_system.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static std::vector<std::string> captured;
static int count(const std::string &needle) {
  int n = 0;
  for (const auto &l : captured)
    if (l.find(needle) != std::string::npos) n++;
  return n;
}

struct Hand : BaseComponent {};
struct Transform2 : BaseComponent { float x = 0; };
struct StepEvent : BaseComponent {};
struct Ball : BaseComponent { int held_by = -1; };
struct Command : BaseComponent {};
struct WorldState : BaseComponent { int steps = 0; };
struct StepTracker : BaseComponent { int last = 0; };
struct Tuning : BaseComponent {
  int gravity = 0;
  explicit Tuning(int g = 0) : gravity(g) {}
};
struct Lonely : BaseComponent {};
struct AlsoLonely : BaseComponent {};
struct Missing : BaseComponent {};

int main() {
  log_sink_fn = [](const char *level, const char *message) {
    captured.emplace_back(std::string(level) + " " + message);
  };

  // --- Not<T> actually filters -------------------------------------------
  {
    EntityCollection ec;
    auto &a = ec.createEntity();
    a.addComponent<Hand>(); a.addComponent<Transform2>();
    auto &b = ec.createEntity();
    b.addComponent<Hand>(); b.addComponent<Transform2>();
    b.addComponent<StepEvent>();
    auto &c = ec.createEntity();
    c.addComponent<Transform2>();
    ec.merge_entity_arrays();

    struct Steps : System<Hand, Transform2, Not<StepEvent>> {
      std::vector<int> ids;
      void for_each_with(Entity &e, Hand &, Transform2 &, float) override {
        ids.push_back(e.id);
      }
    };
    Steps steps;
    for (auto &e : ec.get_entities_for_mod()) steps.for_each(*e, 0.f);
    check(steps.ids.size() == 1 && steps.ids[0] == a.id,
          "Not<StepEvent> leaves only the hand without one");
    // The const pass has to agree, or a render system draws what the
    // update system skipped.
    struct StepsConst : System<Hand, Transform2, Not<StepEvent>> {
      mutable int n = 0;
      void for_each_with(const Entity &, const Hand &, const Transform2 &,
                         float) const override { n++; }
    };
    StepsConst sc;
    const SystemBase &base = sc;
    for (auto &e : ec.get_entities_for_mod()) base.for_each(*e, 0.f);
    check(sc.n == 1, "the const pass filters the same way");
    struct NotFirst : System<Not<StepEvent>, Hand> {
      int n = 0;
      void for_each_with(Entity &, Hand &, float) override { n++; }
    };
    NotFirst nf;
    for (auto &e : ec.get_entities_for_mod()) nf.for_each(*e, 0.f);
    check(nf.n == 1, "Not<> works wherever it sits in the list");
    struct OnlyNot : System<Not<StepEvent>> {
      int n = 0;
      void for_each_with(Entity &, float) override { n++; }
    };
    OnlyNot on;
    for (auto &e : ec.get_entities_for_mod()) on.for_each(*e, 0.f);
    check(on.n == 2, "a system of nothing but Not<T> scans the rest");
  }

  // --- entity.destroy() ---------------------------------------------------
  {
    EntityCollection ec;
    auto &e = ec.createEntity();
    e.addComponent<Ball>();
    ec.merge_entity_arrays();
    e.destroy();
    e.destroy();
    check(e.cleanup, "destroy() marks the entity, twice is harmless");
    check(ec.get_entities().size() == 1,
          "destruction stays deferred until the sweep");
    ec.cleanup();
    check(ec.get_entities().empty(), "the sweep takes it");
  }

  // --- Singletons that share an entity ------------------------------------
  {
    EntityCollection ec;
    EntityHelper::set_default_collection(&ec);
    Entity &state = ec.add_singleton_group<WorldState, StepTracker>();
    check(state.has<WorldState>() && state.has<StepTracker>(),
          "the group lives on one entity");
    check(&ec.get_singleton<WorldState>().get() == &state &&
              &ec.get_singleton<StepTracker>().get() == &state,
          "both singletons resolve to that entity");
    Tuning &tuning = ec.add_singleton_on<Tuning>(state, 9);
    check(tuning.gravity == 9 && &ec.get_singleton<Tuning>().get() == &state,
          "add_singleton_on forwards constructor arguments");
    struct Decay : System<WorldState, StepTracker> {
      int n = 0;
      void for_each_with(Entity &, WorldState &w, StepTracker &, float) override {
        n++; w.steps++;
      }
    };
    Decay decay;
    for (auto &e : ec.get_entities_for_mod()) decay.for_each(*e, 0.f);
    check(decay.n == 1, "a system wanting both singletons matches");
    check(singleton<WorldState>().steps == 1,
          "singleton<T>() is the component itself");
    check(&singleton<WorldState>() == &get_singleton<WorldState>(),
          "the old free spelling still means the same thing");

    // And the trap the docs now name: separate add_singleton calls put
    // singletons on separate entities, so nothing matches both.
    ec.add_singleton<Lonely>();
    ec.add_singleton<AlsoLonely>();
    check(&ec.get_singleton<Lonely>().get() !=
              &ec.get_singleton<AlsoLonely>().get(),
          "add_singleton still gives each singleton its own entity");
    struct Both : System<Lonely, AlsoLonely> {
      int n = 0;
      void for_each_with(Entity &, Lonely &, AlsoLonely &, float) override { n++; }
    };
    Both both;
    for (auto &e : ec.get_entities_for_mod()) both.for_each(*e, 0.f);
    check(both.n == 0, "which is why grouping exists");

    // --- CachedSingleton --------------------------------------------------
    CachedSingleton<WorldState> cache;
    check(cache.get() == &singleton<WorldState>(), "the cache resolves");
    check(&cache.enforce() == &singleton<WorldState>(),
          "enforce() returns a reference when it's there");
    const CachedSingleton<WorldState> &const_cache = cache;
    check(const_cache.get()->steps == 1, "const get() reads");
    const_cache.get_mutable()->steps = 5;
    check(singleton<WorldState>().steps == 5,
          "get_mutable() lets render code write singleton state");
    check(const_cache.enforce().steps == 5, "const enforce() reads too");
    CachedSingleton<Missing> missing;
    check(missing.get() == nullptr, "get() still answers null when absent");
    std::fflush(nullptr);
    const pid_t pid = ::fork();
    if (pid == 0) {
      CachedSingleton<Missing> m;
      (void)m.enforce();
      _exit(0);
    }
    int status = 0;
    ::waitpid(pid, &status, 0);
    check(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT,
          "enforce() aborts on a missing singleton instead of returning null");
    EntityHelper::set_default_collection(nullptr);
  }

  // --- Indexed fields -----------------------------------------------------
  {
    EntityCollection ec;
    auto &e = ec.createEntity();
    e.addComponent<Ball>().held_by = 1;
    auto &other = ec.createEntity();
    other.addComponent<Ball>().held_by = 1;
    ec.cleanup();
    ec.add_index<Ball>([](const Ball &b) { return b.held_by; });
    check(ec.indexed<Ball, int>(1).size() == 2, "the index starts right");
    const std::size_t rebuilds = EntityCollection::stats().index_rebuilds;
    check(ec.mutate_indexed<Ball>(e, [](Ball &b) { b.held_by = 2; }),
          "mutate_indexed reports it ran");
    check(!ec.indexes_are_fresh(), "and the index knows it's stale");
    check(ec.indexed<Ball, int>(1).size() == 1 &&
              ec.indexed<Ball, int>(2).size() == 1,
          "the next lookup answers with the new key, no second line needed");
    check(EntityCollection::stats().index_rebuilds == rebuilds + 1,
          "one lazy rebuild, not one per mutation");
    captured.clear();
    check(!ec.mutate_indexed<Command>(e, [](Command &) {
            fprintf(stderr, "must not run\n");
          }),
          "a missing component refuses instead of dereferencing nothing");
    check(count("[ERROR] mutate_indexed") == 1, "and says why");
  }

  // --- Temp entities a query couldn't match -------------------------------
  {
    EntityCollection ec;
    auto &ball = ec.createEntity();
    ball.addComponent<Ball>();
    ec.merge_entity_arrays();
    auto &pending = ec.createEntity();
    pending.addComponent<Command>();
    captured.clear();
    const auto balls = EntityQuery(ec).whereHasComponent<Ball>().gen();
    check(balls.size() == 1, "the query finds the merged ball");
    check(count("query will miss") == 0,
          "a pending command entity doesn't make a ball query error");
    captured.clear();
    const auto commands = EntityQuery(ec).whereHasComponent<Command>().gen();
    check(commands.empty(), "the pending entity really is missed");
    check(count("query will miss 1 ents in temp") == 1,
          "and a query that could have matched it still errors");
    captured.clear();
    (void)EntityQuery(ec).gen();
    check(count("query will miss 1 ents in temp") == 1,
          "a query with no component requirement can't prove anything, so it warns");
    // take(1) is stateful. If the warning ran the filters against temp to
    // decide, the pending ball would spend the one slot.
    auto &pending_ball = ec.createEntity();
    pending_ball.addComponent<Ball>();
    captured.clear();
    check(EntityQuery(ec).whereHasComponent<Ball>().take(1).gen().size() == 1,
          "deciding to warn doesn't consume take(1)");
    check(count("query will miss 1 ents in temp") == 1,
          "only the pending ball counts, not the command beside it");
    captured.clear();
    auto unrun = EntityQuery(ec).whereHasComponent<Ball>();
    (void)unrun;
    check(captured.empty(), "a query nobody runs doesn't warn");
  }

  // --- Render passes, default configuration -------------------------------
  {
    EntityCollection ec;
    EntityHelper::set_default_collection(&ec);
    ec.createEntity().addComponent<Ball>();
    ec.merge_entity_arrays();
    struct Passes : System<> {
      int plain = 0;
      mutable int constant = 0;
      bool should_iterate() const override { return false; }
      void once(float) override { plain++; }
      void once(float) const override { constant++; }
    };
    auto passes = std::make_unique<Passes>();
    Passes &p = *passes;
    int lambda = 0, lambda_state = 0;
    SystemManager sm;
    sm.register_render_system(std::move(passes));
    sm.register_render_system(make_render_system(
        [&](float) mutable { lambda++; lambda_state += 3; }));
    sm.render_all(0.016f);
    check(p.plain == 1 && p.constant == 1,
          "by default a render list runs the non-const pass, then the const one");
    check(lambda == 1 && lambda_state == 3,
          "a lambda render system runs once, and a mutable lambda compiles");
    EntityHelper::set_default_collection(nullptr);
  }

  log_sink_fn = nullptr;
  printf("core_hygiene_test: %d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
