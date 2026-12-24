#define FMT_HEADER_ONLY
#include <fmt/format.h>
#include <afterhours/src/plugins/prefabs_json.h>

#include <cstdio>
#include <functional>
#include <string>

using namespace afterhours;
static int run = 0, passed = 0;
static void check(bool c, const char *e, int l) {
  run++;
  if (c) passed++; else fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check((e), #e, __LINE__)

struct Transform : BaseComponent { float x = 0, y = 0; };
struct IsSolid : BaseComponent {};
struct Health : BaseComponent { int hp = 10; };
struct Container : BaseComponent { int slots = 1; std::string holds; };
struct HasWork : BaseComponent {
  float speed = 1.f;
  std::function<void()> work;
};

int main() {
  EntityCollection ec;
  const auto furniture = prefabs::bundle(prefabs::component<Transform>(),
                                         prefabs::component<IsSolid>());
  int worked = 0;
  prefabs::Registry registry;
  registry.define_bundle(
      "ice_machine",
      prefabs::bundle(furniture, prefabs::component_with<Container>([](Container &c) { c.slots = 4; c.holds = "ice"; }),
                      prefabs::component_with<HasWork>([&](HasWork &w) {
                        w.speed = 1.5f;
                        w.work = [&] { worked++; };
                      })));
  // A variant is the base plus the one component it changes.
  registry.define_bundle(
      "big_ice_machine",
      prefabs::bundle(*registry.bundle_of("ice_machine"),
                      prefabs::component_with<Container>([](Container &c) { c.slots = 8; c.holds = "ice"; })));

  auto e = registry.spawn(ec, "ice_machine");
  CHECK(e.has_value());
  CHECK(e.asE().has<Transform>() && e.asE().has<IsSolid>() &&
        e.asE().get<Container>().slots == 4 &&
        e.asE().get<HasWork>().speed == 1.5f);
  e.asE().get<HasWork>().work();
  CHECK(worked == 1);
  auto big = registry.spawn(ec, "big_ice_machine");
  CHECK(big.asE().get<Container>().slots == 8);
  CHECK(big.asE().has<IsSolid>() && big.asE().has<HasWork>());

  const auto described = registry.bundle_of("ice_machine");
  CHECK(described && described->parts.size() == 4);
  CHECK(described && described->contains("Transform"));
  // Retuning is not a format change; gaining a component is.
  const auto retuned = prefabs::bundle(*described, prefabs::component_with<Container>([](Container &c) { c.slots = 99; }));
  CHECK(retuned.signature() == described->signature());
  const auto grown = prefabs::bundle(*described, prefabs::component<Health>());
  CHECK(grown.signature() != described->signature());
  registry.define("lambda_only", [](Entity &ent) { ent.addComponent<Health>(); });
  CHECK(!registry.bundle_of("lambda_only").has_value());

  // The same bundles from a file.
  prefabs::Catalog catalog;
  catalog.component<Transform>("transform",
                               prefabs::json_field("x", &Transform::x),
                               prefabs::json_field("y", &Transform::y));
  catalog.component<IsSolid>("solid");
  catalog.component<Health>("health", prefabs::json_field("hp", &Health::hp));
  catalog.component<Container>("container",
                               prefabs::json_field("slots", &Container::slots),
                               prefabs::json_field("holds", &Container::holds));
  std::string error;
  CHECK(prefabs::load_json(registry, catalog,
                           Json::parse(R"({
      "counter": {"components": {"transform": {}, "solid": {}}},
      "register": {"includes": ["counter"],
                   "components": {"health": {"hp": 5},
                                  "container": {"slots": 2, "holds": "coins"}}}
    })"),
                           &error));
  auto reg = registry.spawn(ec, "register");
  CHECK(reg.has_value() && reg.asE().has<IsSolid>() &&
        reg.asE().get<Health>().hp == 5 &&
        reg.asE().get<Container>().holds == "coins");
  CHECK(registry.bundle_of("register")->component_names().size() == 4);

  // Typos, cycles, and wrong types define nothing at all.
  for (const char *bad : {
           R"({"x": {"components": {"helth": {}}}})",
           R"({"x": {"components": {"health": {"hpp": 1}}}})",
           R"({"x": {"components": {"health": {"hp": "many"}}}})",
           R"({"x": {"includes": ["y"]}, "y": {"includes": ["x"]}})",
           R"({"good": {"components": {"solid": {}}},
               "x": {"includes": ["missing"]}})",
       }) {
    error.clear();
    CHECK(!prefabs::load_json(registry, catalog, Json::parse(bad), &error));
    printf("  refused: %s\n", error.c_str());
    CHECK(!error.empty() && !registry.has("x") && !registry.has("good"));
  }

  printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
