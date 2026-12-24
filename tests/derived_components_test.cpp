// Derived<T> limits the subclass search to the component that needs it.
// Exact components can then seed membership candidates, and one exact
// registered singleton bounds a system to one possible entity.
#include "ui_test_harness.h"
#include <afterhours/src/plugin.h>

#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;

struct State : BaseComponent {
  int value = 0;
};
struct DropdownState : State {};
struct Exact : BaseComponent {
  int value = 0;
};
struct SubExact : Exact {};
struct Anchor : BaseComponent {};
struct OtherAnchor : BaseComponent {};
struct Filler : BaseComponent {};

struct Mixed : System<Derived<State>, Exact> {
  std::vector<EntityID> seen;
  std::vector<const State *> states;
  void for_each_with(Entity &e, State &state, Exact &, float) override {
    seen.push_back(e.id);
    states.push_back(&state);
  }
};

TEST(mixed_exact_and_derived) {
  EntityCollection coll;
  Entity &base = coll.createEntity();
  base.addComponent<State>().value = 1;
  base.addComponent<Exact>();
  Entity &sub = coll.createEntity();
  DropdownState *dropdown = &sub.addComponent<DropdownState>();
  dropdown->value = 2;
  sub.addComponent<Exact>();
  Entity &wrong_exact = coll.createEntity();
  wrong_exact.addComponent<DropdownState>();
  wrong_exact.addComponent<SubExact>();
  coll.createEntity().addComponent<DropdownState>();
  for (int i = 0; i < 200; ++i)
    coll.createEntity().addComponent<Filler>();
  coll.merge_entity_arrays();

  Mixed sys;
  const auto *requirements = sys.membership_requirements();
  CHECK(requirements != nullptr && requirements->size() == 1);
  CHECK(requirements != nullptr && !requirements->empty() &&
        (*requirements)[0] == components::get_type_id<Exact>());
  const int visited =
      run_system_over(sys, coll.get_entities_for_mod(), 0.f, coll, false);
  printf("    mixed: %d visited of %zu entities\n", visited,
         coll.get_entities().size());
  CHECK(visited == 2);
  CHECK((sys.seen == std::vector<EntityID>{base.id, sub.id}));
  CHECK(sys.states.size() == 2 && sys.states[1] == dropdown);
  CHECK(sys.states.size() == 2 && sys.states[1]->value == 2);

  struct ExactOnly : System<State, Exact> {
    std::vector<EntityID> seen;
    void for_each_with(Entity &e, State &, Exact &, float) override {
      seen.push_back(e.id);
    }
  } exact;
  run_system_over(exact, coll.get_entities_for_mod(), 0.f, coll, false);
  CHECK((exact.seen == std::vector<EntityID>{base.id}));

  struct DerivedOnly : System<Derived<State>> {
    int seen = 0;
    void for_each_with(Entity &, State &, float) override { ++seen; }
  } derived;
  CHECK(derived.membership_requirements() == nullptr);
  CHECK(!derived.only_possible_match(coll).has_value());
  const int scanned =
      run_system_over(derived, coll.get_entities_for_mod(), 0.f, coll, false);
  CHECK(scanned == static_cast<int>(coll.get_entities().size()));
  CHECK(derived.seen == 4);
}

TEST(legacy_flag_and_const_and_tags) {
  EntityCollection coll;
  Entity &sub = coll.createEntity();
  sub.addComponent<DropdownState>();
  sub.addComponent<SubExact>();
  coll.createEntity().addComponent<Filler>();
  coll.merge_entity_arrays();

  struct Legacy : System<State, Exact> {
    int seen = 0;
    void for_each_with_derived(Entity &, State &, Exact &, float) override {
      ++seen;
    }
  } legacy;
  legacy.include_derived_children = true;
  CHECK(!legacy.only_possible_match(coll).has_value());
  CHECK(run_system_over(legacy, coll.get_entities_for_mod(), 0.f, coll,
                        false) == 2);
  CHECK(legacy.seen == 1);

  struct ConstMixed : System<Derived<State>> {
    mutable int seen = 0;
    void for_each_with(const Entity &, const State &, float) const override {
      ++seen;
    }
  } const_sys;
  const ConstMixed &const_ref = const_sys;
  run_system_over(const_ref, coll.get_entities_for_mod(), 0.f, coll, false);
  CHECK(const_sys.seen == 1);

  enum class Tag : TagId { Wanted = 1 };
  sub.enableTag(Tag::Wanted);
  Entity &untagged = coll.createEntity();
  untagged.addComponent<DropdownState>();
  coll.merge_entity_arrays();
  struct Tagged : System<Derived<State>, tags::All<Tag::Wanted>> {
    std::vector<EntityID> seen;
    void for_each_with(Entity &e, State &, float) override {
      seen.push_back(e.id);
    }
  } tagged;
  run_system_over(tagged, coll.get_entities_for_mod(), 0.f, coll, false);
  CHECK((tagged.seen == std::vector<EntityID>{sub.id}));
}

TEST(one_exact_singleton_bounds_derived_and_plain_systems) {
  EntityCollection coll;
  Entity &host = coll.createEntity();
  host.addComponent<DropdownState>();
  host.addComponent<Exact>();
  host.addComponent<Anchor>();
  coll.registerSingleton<Anchor>(host);
  for (int i = 0; i < 500; ++i) {
    Entity &e = coll.createEntity();
    e.addComponent<DropdownState>();
    e.addComponent<Exact>();
  }
  coll.merge_entity_arrays();

  struct DerivedHost : System<Derived<State>, Anchor> {
    std::vector<EntityID> seen;
    void for_each_with(Entity &e, State &, Anchor &, float) override {
      seen.push_back(e.id);
    }
  } derived;
  CHECK(derived.only_possible_match(coll).value() == &host);
  const int derived_visited =
      run_system_over(derived, coll.get_entities_for_mod(), 0.f, coll, false);
  printf("    derived+singleton: %d visited of %zu\n", derived_visited,
         coll.get_entities().size());
  CHECK(derived_visited == 1);
  CHECK((derived.seen == std::vector<EntityID>{host.id}));

  struct PlainHost : System<Exact, Anchor> {
    int seen = 0;
    void for_each_with(Entity &, Exact &, Anchor &, float) override {
      ++seen;
    }
  } plain;
  CHECK(run_system_over(plain, coll.get_entities_for_mod(), 0.f, coll,
                        false) == 1);
  CHECK(plain.seen == 1);

  EntityCollection split;
  Entity &a = split.createEntity();
  a.addComponent<Anchor>();
  split.registerSingleton<Anchor>(a);
  Entity &b = split.createEntity();
  b.addComponent<OtherAnchor>();
  b.addComponent<DropdownState>();
  split.registerSingleton<OtherAnchor>(b);
  for (int i = 0; i < 50; ++i)
    split.createEntity().addComponent<Filler>();
  split.merge_entity_arrays();
  struct Both : System<Anchor, OtherAnchor> {
    int seen = 0;
    void for_each_with(Entity &, Anchor &, OtherAnchor &, float) override {
      ++seen;
    }
  } both;
  CHECK(run_system_over(both, split.get_entities_for_mod(), 0.f, split,
                        false) == 1);
  CHECK(both.seen == 0);
  developer::EnforceSingleton<Anchor> enforce;
  CHECK(!enforce.only_possible_match(coll).has_value());
  CHECK(run_system_over(enforce, coll.get_entities_for_mod(), 0.f, coll,
                        false) == 1);
  DerivedHost missing;
  CHECK(run_system_over(missing, split.get_entities_for_mod(), 0.f, split,
                        false) == 1);
  CHECK(missing.seen.empty());
}

namespace {
std::vector<std::string> draw_signature() {
  std::vector<std::string> out;
  for (const auto &call : draw_calls())
    out.push_back(fmt::format("{}|{}|{:.1f},{:.1f},{:.1f},{:.1f}|{},{},{},{}",
                              call.op, call.text, call.rect.x, call.rect.y,
                              call.rect.width, call.rect.height, call.color.r,
                              call.color.g, call.color.b, call.color.a));
  return out;
}

template <typename Renderer>
std::pair<int, std::vector<std::string>> pose_renderer(bool legacy,
                                                        std::size_t &total) {
  ui_test::ImmTestHarness h;
  auto &fonts = h.context_entity().addComponent<FontManager>();
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.coll.registerSingleton<UIContext<ui_test::TestInputAction>>(
      h.context_entity());
  h.coll.registerSingleton<FontManager>(h.context_entity());
  h.begin_frame();
  imm::label(h.context(), imm::mk(h.root(), 0), "Still here",
             imm::ComponentConfig{}
                 .with_size({pixels(200), pixels(40)})
                 .with_custom_background(Color{30, 60, 90, 255})
                 .with_border(Color{200, 100, 50, 255}, pixels(3)));
  h.layout_only();
  for (int i = 0; i < 300; ++i)
    h.coll.createEntity().addComponent<Filler>();
  h.coll.merge_entity_arrays();
  total = h.coll.get_entities().size();
  clear_draw_calls();
  Renderer renderer;
  renderer.include_derived_children = legacy;
  const int visited =
      run_system_over(renderer, h.coll.get_entities_for_mod(), 0.f, h.coll,
                      true);
  return {visited, draw_signature()};
}
} // namespace

TEST(renderers_visit_the_singleton_and_draw_the_same) {
  std::size_t total = 0;
  const auto imm_before =
      pose_renderer<RenderImm<ui_test::TestInputAction>>(true, total);
  std::size_t imm_total = 0;
  const auto imm_after =
      pose_renderer<RenderImm<ui_test::TestInputAction>>(false, imm_total);
  printf("    RenderImm: %d -> %d visited of %zu, %zu draws\n",
         imm_before.first, imm_after.first, imm_total,
         imm_after.second.size());
  CHECK(imm_before.first == static_cast<int>(total));
  CHECK(imm_after.first == 1);
  CHECK(!imm_after.second.empty());
  CHECK(imm_before.second == imm_after.second);

  const auto batched_before =
      pose_renderer<RenderBatched<ui_test::TestInputAction>>(true, total);
  const auto batched_after =
      pose_renderer<RenderBatched<ui_test::TestInputAction>>(false, total);
  printf("    RenderBatched: %d -> %d visited of %zu, %zu draws\n",
         batched_before.first, batched_after.first, total,
         batched_after.second.size());
  CHECK(batched_before.first == static_cast<int>(total));
  CHECK(batched_after.first == 1);
  CHECK(!batched_after.second.empty());
  CHECK(batched_before.second == batched_after.second);
}

int main() { return ui_test::run_registered_tests("derived components"); }
