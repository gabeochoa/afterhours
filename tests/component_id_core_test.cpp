// Component-id cores under Entity and the singletons, and a
// run_system_over that only knows SystemBase.
//
// The risky parts are not the lookups. They are the const render pass still
// picking the const virtuals (the mutable and const iteration hooks are
// separate virtuals, and neither forwards to the other), derived children
// still scanning, and a missing singleton still answering null rather than a
// dummy. Built twice: component_id_core_debug_test defines
// AFTER_HOURS_DEBUG, where the logging helpers this split exists for live.

#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>

#include <cstdio>
#include <memory>
#include <string>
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

struct Alpha : BaseComponent {
  int value = 0;
};
struct AlphaChild : Alpha {};
struct Bravo : BaseComponent {};
struct Never : BaseComponent {};
struct AlsoNever : BaseComponent {};

// Records which spelling of every hook ran.
struct Probe : System<Alpha> {
  mutable std::vector<std::string> events;

  void on_iteration_begin(float) override { events.push_back("begin"); }
  void on_iteration_begin(float) const override {
    events.push_back("const begin");
  }
  void on_iteration_end(float) override { events.push_back("end"); }
  void on_iteration_end(float) const override {
    events.push_back("const end");
  }
  void for_each_with(Entity &, Alpha &a, float) override {
    events.push_back("alpha " + std::to_string(a.value));
  }
  void for_each_with(const Entity &, const Alpha &a, float) const override {
    events.push_back("const alpha " + std::to_string(a.value));
  }
  void for_each_with_derived(Entity &, Alpha &a, float) override {
    events.push_back("derived " + std::to_string(a.value));
  }
  void for_each_with_derived(const Entity &, const Alpha &a, float) const
      override {
    events.push_back("const derived " + std::to_string(a.value));
  }
};

int main() {
  const ComponentID alpha_id = components::get_type_id<Alpha>();
  const ComponentID bravo_id = components::get_type_id<Bravo>();

  // Entity cores and the typed spellings agree, bounds included.
  {
    Entity e;
    CHECK(!e.has_id(alpha_id));
    CHECK(e.get_id(alpha_id) == nullptr);
    CHECK(!e.has_id(max_num_components));
    CHECK(!e.has_id(max_num_components + 100));
    CHECK(e.get_id(max_num_components + 100) == nullptr);
    e.remove_id(alpha_id);
    e.remove_id(max_num_components + 100);
    e.install_id(max_num_components + 100, std::make_unique<Alpha>());
    CHECK(!e.has<Alpha>());

    const std::size_t before = component_generation<Alpha>();
    e.addComponent<Alpha>().value = 7;
    CHECK(e.has_id(alpha_id));
    CHECK(e.has<Alpha>());
    CHECK(e.get_id(alpha_id) == &e.get<Alpha>());
    const Entity &const_e = e;
    CHECK(const_e.get_id(alpha_id) == &const_e.get<Alpha>());
    CHECK(component_generation<Alpha>() > before);

    // Installed by id, read by type, and the other way round.
    e.install_id(bravo_id, std::make_unique<Bravo>());
    CHECK(e.has<Bravo>());
    CHECK(e.has<Alpha, Bravo>());
    CHECK(e.has_any<Bravo, Never>());
    CHECK(e.is_missing<Never>());

    e.removeComponent<Bravo>();
    CHECK(!e.has_id(bravo_id));
    e.removeComponent<Bravo>();
    CHECK(!e.has<Bravo>());

    const std::size_t installed = component_generation<Alpha>();
    e.remove_id(alpha_id);
    CHECK(!e.has<Alpha>());
    CHECK(e.get_id(alpha_id) == nullptr);
    CHECK(component_generation<Alpha>() > installed);

    // Derived components still scan, by dynamic_cast, as they must.
    Entity child;
    child.addComponent<AlphaChild>().value = 3;
    CHECK(!child.has<Alpha>());
    CHECK(child.has_child_of<Alpha>());
    CHECK(child.get_with_child<Alpha>().value == 3);
    const Entity &const_child = child;
    CHECK(const_child.get_with_child<Alpha>().value == 3);
  }

  // Singletons: registration, lookup, missing, null, and no dummy per type.
  {
    EntityCollection ec;
    Entity &host = ec.createEntity();
    host.addComponent<Alpha>().value = 11;
    ec.registerSingleton<Alpha>(host);
    ec.cleanup();

    CHECK(ec.has_singleton<Alpha>());
    CHECK(ec.has_singleton_id(alpha_id));
    CHECK(!ec.has_singleton<Bravo>());
    CHECK(&ec.get_singleton<Alpha>().get() == &host);
    CHECK(&ec.singleton_entity_id(alpha_id).get() == &host);
    CHECK(ec.get_singleton_cmp<Alpha>() == &host.get<Alpha>());
    CHECK(ec.get_singleton_cmp_const<Alpha>() == &host.get<Alpha>());
    CHECK(ec.singleton_component_id(alpha_id) == &host.get<Alpha>());
    CHECK(ec.get_singleton_cmp_enforce<Alpha>().value == 11);
    auto [alpha, bravo] = ec.get_unique<Alpha, Bravo>();
    CHECK(alpha == &host.get<Alpha>());
    CHECK(bravo == nullptr);

    // A second registration logs and does not overwrite, as before.
    Entity &other = ec.createEntity();
    other.addComponent<Alpha>().value = 99;
    ec.registerSingleton<Alpha>(other);
    ec.cleanup();
    CHECK(ec.get_singleton_cmp<Alpha>()->value == 11);

    // Missing answers null, and the reference spelling hands back one shared
    // dummy rather than one per type.
    CHECK(ec.get_singleton_cmp<Never>() == nullptr);
    CHECK(ec.get_singleton_cmp_const<Never>() == nullptr);
    CHECK(&ec.get_singleton<Never>().get() ==
          &ec.get_singleton<AlsoNever>().get());
    CHECK(!ec.singleton_entity_if_registered(components::get_type_id<Never>())
               .has_value());

    // A null in the map, and a registered entity without the component.
    ec.singletonMap[components::get_type_id<Never>()] = nullptr;
    CHECK(ec.get_singleton_cmp<Never>() == nullptr);
    ec.register_singleton_id(bravo_id, host, "Bravo");
    CHECK(ec.has_singleton<Bravo>());
    CHECK(ec.get_singleton_cmp<Bravo>() == nullptr);

    EntityCollection added;
    Bravo &cmp = added.add_singleton<Bravo>();
    CHECK(added.get_singleton_cmp<Bravo>() == &cmp);
  }

  // One iteration pass, both spellings, concrete system types named directly.
  {
    EntityCollection ec;
    for (int i = 0; i < 3; i++)
      ec.createEntity().addComponent<Alpha>().value = i;
    ec.createEntity();
    ec.createEntity().addComponent<AlphaChild>().value = 9;
    ec.cleanup();
    auto &entities = ec.get_entities_for_mod();

    Probe probe;
    CHECK(run_system_over(probe, entities, 0.f, ec, false) == 3);
    CHECK((probe.events == std::vector<std::string>{
                               "begin", "alpha 0", "alpha 1", "alpha 2",
                               "end"}));

    // The const pass is the whole reason this was a template.
    Probe const_probe;
    const Probe &as_const = const_probe;
    CHECK(run_system_over(as_const, entities, 0.f, ec, false) == 3);
    CHECK((const_probe.events ==
           std::vector<std::string>{"const begin", "const alpha 0",
                                    "const alpha 1", "const alpha 2",
                                    "const end"}));

    // Through SystemBase, which is how the manager and the UI runner call it.
    Probe erased;
    SystemBase &base = erased;
    CHECK(run_system_over(base, entities, 0.f, ec, false) == 3);
    const SystemBase &const_base = erased;
    CHECK(run_system_over(const_base, entities, 0.f, ec, false) == 3);
    CHECK(erased.events.size() == 10);
    CHECK(erased.events[5] == "const begin");

    // Derived children scan everything and reach the child.
    Probe derived;
    derived.include_derived_children = true;
    CHECK(run_system_over(derived, entities, 0.f, ec, false) == 5);
    CHECK((derived.events ==
           std::vector<std::string>{"begin", "derived 0", "derived 1",
                                    "derived 2", "derived 9", "end"}));

    Probe const_derived;
    const_derived.include_derived_children = true;
    const Probe &const_derived_ref = const_derived;
    run_system_over(const_derived_ref, entities, 0.f, ec, false);
    CHECK(const_derived.events.size() == 6);
    CHECK(const_derived.events[4] == "const derived 9");

    // skip_cleanup and should_iterate.
    entities[1]->cleanup = true;
    Probe skipping;
    CHECK(run_system_over(skipping, entities, 0.f, ec, true) == 2);
    entities[1]->cleanup = false;

    struct NeverIterates : Probe {
      bool should_iterate() const override { return false; }
    };
    NeverIterates never;
    CHECK(run_system_over(never, entities, 0.f, ec, false) == 0);
    CHECK(never.events.empty());

    // And the manager still runs both passes.
    SystemManager systems;
    auto managed = std::make_unique<Probe>();
    Probe &managed_ref = *managed;
    systems.register_render_system(std::move(managed));
    systems.render_all(0.f);
    // The manager renders the default collection, not this one, so this only
    // pins that both passes opened and closed.
    CHECK(managed_ref.events.size() == 4);
    CHECK(managed_ref.events[0] == "begin");
    CHECK(managed_ref.events[2] == "const begin");
  }

  std::printf("component_id_core_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
