// plain_component_test.cpp
// Rockbottom Odin 8: a game's rules shouldn't need afterhours just because
// one system does.
//
// plain_component_rules.h defines Run and Hand as ordinary structs, and the
// Makefile compiles plain_component_rules.cpp without the afterhours include
// path. This file is the other side: it includes the same header plus the
// ECS, and uses those structs as components everywhere the library asks for
// one. Nothing registers them first, because a registration step is exactly
// the thing a game would forget in one place and remember in another.

#include <cstdio>
#include <memory>
#include <type_traits>
#include <vector>

#include "plain_component_rules.h"

#include <afterhours/src/ecs.h>
#include <afterhours/src/plugins/snapshot.h>

using namespace afterhours;
using rules::Hand;
using rules::Run;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const char *what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what);
}

// The compile-time half of the contract.
static_assert(!std::is_base_of_v<BaseComponent, Run>);
static_assert(std::is_aggregate_v<Run>);
static_assert(is_component<Run>::value);
static_assert(is_component<Not<Run>>::value);
static_assert(!is_component<int>::value, "a scalar has no name to go by");

enum class PlainTag : TagId { Shore = 3 };
static_assert(!is_component<tags::All<PlainTag::Shore>>::value,
              "a tag wrapper in the pack is still a tag, not a component");

// A component the old way, and a subclass of it, so the test can show that
// existing games keep both storage and child discovery.
struct Legacy : BaseComponent {
  int value = 1;
};
struct LegacyChild : Legacy {
  int extra = 2;
};
// The plain version of that hierarchy, which is the documented boundary.
struct LongerRun : Run {
  int bonus = 5;
};

struct NeedsArguments {
  NeedsArguments(int a, float b) : a(a), b(b) {}
  int a;
  float b;
};
struct MoveOnly {
  explicit MoveOnly(int v) : held(std::make_unique<int>(v)) {}
  std::unique_ptr<int> held;
};
struct Sealed final {
  int value = 7;
};
static int plain_destructors = 0;
struct CountsItsDeath {
  ~CountsItsDeath() { plain_destructors++; }
};

struct Advance : System<Run, Hand> {
  int visits = 0;
  void for_each_with(Entity &, Run &run, Hand &hand, const float dt) override {
    visits++;
    rules::advance(run, hand, dt);
  }
};
struct Mixed : System<Run, Legacy> {
  int total = 0;
  void for_each_with(Entity &, Run &run, Legacy &legacy, const float) override {
    total += run.stones + legacy.value;
  }
};
struct ShoreOnly : System<Run, tags::All<PlainTag::Shore>> {
  int visits = 0;
  void for_each_with(Entity &, Run &, const float) override { visits++; }
};
struct ReadOnly : System<Run> {
  mutable int stones_seen = 0;
  void for_each_with(const Entity &, const Run &run, const float) const override {
    stones_seen += run.stones;
  }
};
struct DerivedLegacy : System<Legacy> {
  int visits = 0;
  DerivedLegacy() { include_derived_children = true; }
  void for_each_with_derived(Entity &, Legacy &, const float) override {
    visits++;
  }
};

int main() {
  printf("Running plain component tests...\n");

  // The rules, run by the translation unit that cannot see afterhours.
  check(rules::score_after_a_second() == 9,
        "the rules TU scores a second of play on its own");

  // --- add, get, and every small verb on Entity ----------------------------
  {
    Entity e;
    check(!e.has<Run>(), "a fresh entity has no plain component");
    Run &run = e.addComponent<Run>();
    check(e.has<Run>() && run.stones == 0 && !run.finished,
          "a default plain component keeps its member initializers");
    run.stones = 4;
    check(e.get<Run>().stones == 4, "get hands back the struct itself");
    const Entity &const_e = e;
    check(const_e.get<Run>().stones == 4, "and so does const get");
    Run *before = &e.get<Run>();
    e.addComponent<Hand>(1.5f, 2.5f, 3);
    check(&e.get<Run>() == before,
          "adding another component doesn't move the first one");
    check(e.get<Hand>().x == 1.5f && e.get<Hand>().held == 3,
          "aggregate arguments reach the struct in order");
    check(e.has<Run, Hand>() && e.has_any<Run, Legacy>(),
          "the pack queries see plain and legacy alike");
    check(e.addComponentIfMissing<Run>().stones == 4,
          "addComponentIfMissing keeps what's there");
    check(e.get_or_default(&Run::stones, -1) == 4, "get_or_default reads it");

    Entity spare;
    check(spare.get_or_default(&Run::stones, -1) == -1,
          "and falls back when it isn't there");
    check(spare.toggleComponent<Run>(true) != nullptr && spare.has<Run>(),
          "toggle on adds a plain component");
    check(spare.toggleComponent<Run>(false) == nullptr && !spare.has<Run>(),
          "toggle off removes it");

    e.get<Run>() = Run{9, 2, 0.5f, true};
    check(e.get<Run>().stones == 9 && e.get<Run>().finished,
          "the struct is assignable, which a BaseComponent never was");
    e.removeComponent<Run>();
    check(!e.has<Run>() && e.has<Hand>(), "removing one leaves the other");
    e.removeComponentIfExists<Run>();
    check(e.addComponent<Run>(6, 1, 0.25f, false).stones == 6,
          "a removed plain component can be added again with arguments");
    check(rules::score(e.get<Run>()) == 59,
          "the rules TU's function scores the ECS's copy of the struct");
  }

  // --- shapes boxing could plausibly have broken -----------------------------
  {
    Entity e;
    check(e.addComponent<NeedsArguments>(3, 0.5f).a == 3,
          "a plain component with no default constructor");
    check(*e.addComponent<MoveOnly>(11).held == 11,
          "a move-only plain component");
    check(e.addComponent<Sealed>().value == 7, "a final plain component");
    check(e.addComponent<Legacy>().value == 1,
          "a BaseComponent beside them, unchanged");
    check(components::get_type_id<Run>() != components::get_type_id<Hand>(),
          "plain types get their own component ids");
  }
  {
    Entity e;
    e.addComponent<CountsItsDeath>();
    e.addComponent<MoveOnly>(1);
    const int before = plain_destructors;
    e.clear_components();
    check(plain_destructors == before + 1,
          "clear_components runs the plain destructor once");
    check(!e.has<CountsItsDeath>() && !e.has<MoveOnly>(),
          "and clears the bits");
  }

  // --- systems, tags, and the const pass ------------------------------------
  {
    EntityCollection coll;
    Entity &playing = coll.createEntity();
    playing.addComponent<Run>();
    playing.addComponent<Hand>(0.f, 0.f, 3);
    playing.addComponent<Legacy>().value = 100;
    playing.enableTag(PlainTag::Shore);
    Entity &no_hand = coll.createEntity();
    no_hand.addComponent<Run>(2, 0, 0.f, false);
    Entity &no_run = coll.createEntity();
    no_run.addComponent<Hand>();
    no_run.addComponent<Legacy>();
    coll.merge_entity_arrays();
    auto &entities = coll.get_entities_for_mod();

    Advance advance;
    for (int i = 0; i < 4; ++i)
      run_system_over(advance, entities, 0.25f, coll, false);
    check(advance.visits == 4,
          "System<Run, Hand> visits only the entity holding both");
    check(playing.get<Run>().stones == 1 && playing.get<Run>().throws == 1,
          "and the rules ran on ECS state for a second");
    check(rules::score(playing.get<Run>()) == rules::score_after_a_second(),
          "the ECS and the library-free TU reach the same score");
    check(playing.get<Hand>().x == 2.f && playing.get<Hand>().held == 2,
          "the second plain component moved too");
    check(no_hand.get<Run>().elapsed == 0.f, "the unmatched entity didn't");

    Mixed mixed;
    run_system_over(mixed, entities, 0.f, coll, false);
    check(mixed.total == 101, "a pack can mix a plain struct and a legacy one");

    ShoreOnly shore;
    run_system_over(shore, entities, 0.f, coll, false);
    check(shore.visits == 1, "tags:: in the pack still filters, not a component");

    const ReadOnly read_only;
    read_only.for_each(static_cast<const Entity &>(playing), 0.f);
    read_only.for_each(static_cast<const Entity &>(no_run), 0.f);
    check(read_only.stones_seen == 1, "the const for_each sees plain state");

    // --- queries and indexes -------------------------------------------------
    check(EntityQuery(coll).whereHasComponent<Run>().gen_count() == 2,
          "whereHasComponent counts plain holders");
    check(EntityQuery(coll).whereHasComponent<Run, Hand>().gen_count() == 1,
          "and the intersection");
    check(EntityQuery(coll).whereMissingComponent<Run>().gen_count() == 1,
          "whereMissingComponent too");
    check(EntityQuery(coll).whereHasComponent<Run>().gen_as<Run>().size() == 2,
          "gen_as hands back the structs");
    coll.add_index<Run>([](const Run &r) { return r.stones; });
    check(coll.indexed<Run, int>(1).size() == 1 &&
              coll.indexed<Run, int>(2).size() == 1 &&
              coll.indexed<Run, int>(3).empty(),
          "a secondary index can key on a plain field");
    check(EntityQuery(coll).whereIndexed<Run>(2).gen_count() == 1,
          "and a query can seed itself from it");
  }

  // --- singletons -------------------------------------------------------------
  {
    EntityCollection coll;
    Run &run = coll.add_singleton<Run>(5, 1, 0.f, false);
    check(run.stones == 5, "add_singleton builds a plain component");
    check(coll.has_singleton<Run>() && coll.get_singleton_cmp<Run>() == &run,
          "and the singleton map finds the same struct");
    check(coll.get_singleton_cmp_const<Run>()->throws == 1,
          "const singleton access works");
    check(&coll.get_singleton_cmp_enforce<Run>() == &run, "enforce too");
    for (int i = 0; i < 20; ++i)
      coll.createEntity().addComponent<Hand>();
    coll.merge_entity_arrays();
    ReadOnly sys;
    check(sys.only_possible_match(coll).has_value(),
          "the singleton iteration shortcut covers plain components");
  }

  // --- the boundary, asserted rather than hoped for --------------------------
  {
    EntityCollection coll;
    Entity &legacy = coll.createEntity();
    legacy.addComponent<LegacyChild>().value = 8;
    Entity &plain = coll.createEntity();
    plain.addComponent<LongerRun>().stones = 6;
    Entity &exact = coll.createEntity();
    exact.addComponent<Run>(1, 0, 0.f, false);
    coll.merge_entity_arrays();

    check(legacy.has_child_of<Legacy>() && !legacy.has<Legacy>(),
          "a BaseComponent subclass is still found by its base");
    check(legacy.get_with_child<Legacy>().value == 8,
          "and read through it");
    check(plain.has<LongerRun>() && plain.get<LongerRun>().bonus == 5,
          "a plain subclass works as its own exact type");
    check(!plain.has_child_of<Run>(),
          "but has_child_of does not find it by its plain base, as documented");
    check(exact.has_child_of<Run>() && exact.get_with_child<Run>().stones == 1,
          "the exact plain type still answers both calls");

    DerivedLegacy sys;
    run_system_over(sys, coll.get_entities_for_mod(), 0.f, coll, false);
    check(sys.visits == 1,
          "include_derived_children still reaches the legacy subclass");
  }

  // --- snapshot, the one plugin that asserted the base class -----------------
  {
    Entity &e = EntityHelper::createEntity();
    e.addComponent<Run>(12, 3, 0.f, false);
    EntityHelper::merge_entity_arrays();
    struct RunRecord {
      int stones = 0;
    };
    const auto records = snapshot::take_components<Run, RunRecord>(
        [](const Run &r) { return RunRecord{r.stones}; });
    check(records.size() == 1 && records[0].value.stones == 12,
          "snapshot::take_components accepts a plain struct");
    EntityHelper::delete_all_entities_NO_REALLY_I_MEAN_ALL();
  }

  printf("plain_component_test: %d/%d\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
