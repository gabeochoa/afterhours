// No RTTI, compiled the way the profile is used, twice.
//
// tests/Makefile builds this source with -fno-rtti and again with
// -fno-exceptions -fno-rtti, and the static_asserts refuse anything
// else. The five direct RTTI expressions the audit found are all
// exercised here rather than merely absent: index key validation,
// animation track keys, system names captured at registration, and
// declared component ancestry for a custom chain, the in-tree dropdown
// chain, and the templated text area. docs/lite-profile.md says what
// changed for a game.

#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"

#include <afterhours/src/exception_policy.h>
#include <afterhours/src/plugin.h>
#include <afterhours/src/plugins/animation/store.h>
#include <afterhours/src/plugins/lambda_system.h>
#include <afterhours/src/plugins/ui/text_input/text_area_state.h>
#include <afterhours/src/plugins/ui/utilities.h>
#include <afterhours/src/type_token.h>

#include <memory>
#include <string>
#include <vector>

static_assert(AFTER_HOURS_RTTI == 0,
              "no_rtti_profile_test must be built with -fno-rtti; see "
              "tests/Makefile");
#ifdef AFTERHOURS_TEST_BOTH_FLAGS
static_assert(AFTER_HOURS_EXCEPTIONS == 0,
              "the both-flags profile must also be built with "
              "-fno-exceptions; see tests/Makefile");
#endif

using namespace afterhours;

namespace {

struct Health : BaseComponent {
  int hp = 0;
  Health() = default;
  explicit Health(int h) : hp(h) {}
};

struct Animal : BaseComponent {
  int legs = 4;
};

struct Dog : Animal {
  int good = 1;
};

struct Puppy : Dog {};

// Deliberately undeclared. Exact queries find it and nothing else does,
// in this build and in the ordinary one.
struct Cat : Animal {};

struct Regen : System<Health> {
  void for_each_with(Entity &, Health &health, float) override {
    health.hp += 1;
  }
};

struct CountAnimals : System<Animal, Health> {
  int derived = 0;
  int legs = 0;
  void for_each_with_derived(Entity &, Animal &animal, Health &,
                             float) override {
    derived += 1;
    legs += animal.legs;
  }
};

struct Renamed : System<Health> {
  std::string_view name() const override { return "friendly-name"; }
  void for_each_with(Entity &, Health &, float) override {}
};

bool named_for(const SystemBase &system, const char *needle) {
  return system.name().find(needle) != std::string_view::npos;
}

enum class Prop { Slide, Tint };
enum class OtherProp { Slide, Tint };

struct Extension {
  int value = 0;
};

} // namespace

template <> struct afterhours::component_base<Dog> {
  using type = Animal;
};

template <> struct afterhours::component_base<Puppy> {
  using type = Dog;
};

TEST(declared_ancestry_walks_the_whole_chain) {
  Entity entity;
  entity.addComponent<Puppy>();
  CHECK(entity.has<Puppy>());
  CHECK(!entity.has<Dog>() && !entity.has<Animal>());
  CHECK(entity.has_child_of<Puppy>());
  CHECK(entity.has_child_of<Dog>());
  CHECK(entity.has_child_of<Animal>());
  CHECK(entity.has_child_of<BaseComponent>());
  CHECK(!entity.has_child_of<Health>());
  CHECK(entity.get_with_child<Animal>().legs == 4);
  CHECK(entity.get_with_child<Dog>().good == 1);
  const Entity &read_only = entity;
  CHECK(read_only.get_with_child<Animal>().legs == 4);
  // The slot is the identity an erased pointer no longer carries.
  CHECK((components::component_is_a<Animal>(
      components::get_type_id<Puppy>())));
  CHECK((!components::component_is_a<Puppy>(
      components::get_type_id<Animal>())));
  // Both types known here, so this one is still a compile-time answer.
  Puppy puppy;
  CHECK(child_of<Animal>(&puppy));
  CHECK(!child_of<Health>(&puppy));

  Entity cat;
  cat.addComponent<Cat>();
  CHECK(cat.has<Cat>() && cat.has_child_of<Cat>());
  CHECK(!cat.has_child_of<Animal>());

  // Declaring Puppy did not spend an id on anything but Puppy: ancestry
  // is tokens, and ids are still first use.
  CHECK(components::get_type_id<Puppy>() != components::get_type_id<Dog>());
}

TEST(derived_systems_and_exact_queries) {
  EntityCollection collection;
  Entity &puppy = collection.createEntity();
  puppy.addComponent<Puppy>();
  puppy.addComponent<Health>(10);
  Entity &exact = collection.createEntity();
  exact.addComponent<Animal>();
  exact.addComponent<Health>(10);
  Entity &cat = collection.createEntity();
  cat.addComponent<Cat>();
  cat.addComponent<Health>(10);
  collection.merge_entity_arrays();

  EntityHelper::set_default_collection(&collection);
  SystemManager systems;
  auto counter = std::make_unique<CountAnimals>();
  CountAnimals *counted = counter.get();
  counted->include_derived_children = true;
  systems.register_update_system(std::move(counter));
  systems.tick(collection.get_entities_for_mod(), 0.016f);

  // The puppy and the exact animal. The cat declared nothing.
  CHECK(counted->derived == 2 && counted->legs == 8);
  // Queries were exact before this and stay exact.
  CHECK(EntityQuery(collection).whereHasComponent<Animal>().gen().size() == 1);
  CHECK(EntityQuery(collection).whereHasComponent<Puppy>().gen().size() == 1);
  EntityHelper::set_default_collection(nullptr);
}

TEST(in_tree_derived_components) {
  Entity nav;
  nav.addComponent<ui::HasNavigationBarState>(
      ui::HasDropdownState::Options{"one", "two"});
  CHECK(nav.has_child_of<ui::HasDropdownState>());
  CHECK(nav.has_child_of<ui::HasCheckboxState>());
  CHECK(nav.get_with_child<ui::HasDropdownState>().options.size() == 2);

  Entity area;
  area.addComponent<text_input::HasTextAreaState>("hello");
  CHECK(area.has_child_of<text_input::HasTextInputState>());
  CHECK(area.get_with_child<text_input::HasTextInputState>().text() == "hello");
}

TEST(index_tokens_refuse_the_wrong_key) {
  EntityCollection collection;
  collection.add_index<Health>([](const Health &h) { return h.hp; });
  Entity &a = collection.createEntity();
  a.addComponent<Health>(10);
  Entity &b = collection.createEntity();
  b.addComponent<Health>(20);
  collection.merge_entity_arrays();

  CHECK((collection.indexed<Health, int>(10).size() == 1));
  CHECK((collection.indexed<Health, float>(10.f).empty()));
  CHECK((collection.indexed<Health, std::string>("10").empty()));
  CHECK((collection.indexed<Animal, int>(10).empty()));
  CHECK((collection.index_predicate<Health, int>(20)(b)));
  CHECK((!collection.index_predicate<Health, int>(20)(a)));
  CHECK((!collection.index_predicate<Health, float>(20.f)(b)));

  // A hand-stuffed index of the wrong component is not believed either.
  auto wrong = std::make_unique<EntityCollection::Index<Animal, int>>();
  wrong->key_of = [](const Animal &animal) { return animal.legs; };
  collection.indexes[components::get_type_id<Health>()] = std::move(wrong);
  collection.invalidate_indexes();
  CHECK((collection.indexed<Health, int>(10).empty()));
}

TEST(animation_keys_are_type_names) {
  CHECK(motion::track_key(Prop::Slide) != motion::track_key(OtherProp::Slide));
  CHECK(motion::track_key(Prop::Slide) != motion::track_key(Prop::Tint));
  CHECK(motion::track_key(Prop::Slide) == motion::track_key(Prop::Slide));

  motion::HasTracks tracks;
  tracks.track<float>(motion::track_key(Prop::Slide)).from(1.f);
  tracks.track<float>(motion::track_key(OtherProp::Slide)).from(5.f);
  CHECK(tracks.floats.size() == 2);
  CHECK(tracks.track<float>(motion::track_key(Prop::Slide)).value() == 1.f);
  CHECK(tracks.track<float>(motion::track_key(OtherProp::Slide)).value() ==
        5.f);
}

TEST(system_names_are_captured) {
  // Unregistered: the pack, which is all System<Health> can know.
  Regen unregistered;
  CHECK(named_for(unregistered, "System<"));
  CHECK(named_for(unregistered, "Health"));
  CHECK(!named_for(unregistered, "Regen"));

  SystemManager systems;
  systems.register_update_system(std::make_unique<Regen>());
  systems.register_fixed_update_system(std::make_unique<Regen>(), "fixed");
  systems.register_render_system(std::make_unique<Renamed>());
  systems.register_system(Stage::PostUpdate, std::make_unique<CountAnimals>());
  CHECK(named_for(*systems.update_systems_.back(), "Regen"));
  CHECK(named_for(*systems.fixed_update_systems_.back(), "Regen"));
  // An override still wins over the capture.
  CHECK(systems.render_systems_.back()->name() == "friendly-name");
  CHECK(named_for(*systems.post_update_systems.back(), "CountAnimals"));
  CHECK(systems.systems_in_group("fixed").size() == 1);

  // A callback, a plugin, and a lambda factory all erase somewhere.
  systems.register_update_system([](float) {});
  CHECK(named_for(*systems.update_systems_.back(), "CallbackSystem"));
  EntityCollection collection;
  PluginContext context(systems, collection);
  context.add_system(Stage::Update, std::make_unique<Regen>());
  CHECK(named_for(*systems.update_systems_.back(), "Regen"));
  CHECK(named_for(*make_update_system([](float) {}), "LambdaUpdateSystem"));

  // Erased before registration, the pack name is what is left, and
  // named_system is how a factory keeps the derived one.
  std::unique_ptr<SystemBase> erased = std::make_unique<Regen>();
  systems.register_update_system(std::move(erased));
  CHECK(!named_for(*systems.update_systems_.back(), "Regen"));
  std::unique_ptr<SystemBase> factory =
      named_system(std::make_unique<Regen>());
  systems.register_update_system(std::move(factory));
  CHECK(named_for(*systems.update_systems_.back(), "Regen"));

  // The crash handler reads name().data() as a C string.
  const std::string_view name = systems.update_systems_.back()->name();
  CHECK(name.data()[name.size()] == '\0');

  // Bridge vectors erase on the way in and still know their systems.
  const auto layout = ui::make_layout_systems<ui_test::TestInputAction>();
  bool saw_layout = false;
  for (const auto &system : layout)
    saw_layout = saw_layout || named_for(*system, "RunAutoLayout");
  CHECK(saw_layout);
}

TEST(vtables_and_any_survive) {
  // -fno-rtti removes type identity, not virtual dispatch.
  static bool destroyed = false;
  struct Loud : Animal {
    ~Loud() override { destroyed = true; }
  };
  {
    std::unique_ptr<BaseComponent> held = std::make_unique<Loud>();
  }
  CHECK(destroyed);

  // Apple libc++ gives std::any a fallback identity without RTTI, and
  // ComponentConfig extensions are the one place afterhours asks. MSVC
  // is not claimed; see docs/lite-profile.md.
  ui::imm::ComponentConfig config;
  config.extensions.push_back(Extension{7});
  config.extensions.push_back(std::string("other"));
  const Extension *found = ui::imm::extensions_of<Extension>(config);
  CHECK(found && found->value == 7);
  CHECK(ui::imm::extensions_of<Health>(config) == nullptr);
}

int main() { return ui_test::run_registered_tests("no_rtti_profile_test"); }
