// gcc_conformance_test.cpp
// Regression test for hanabi #602: core/system.h used to spell the empty
// component list as explicit specializations of HasAllComponents<>,
// CallWithComponents<> and CallWithChildComponents<> inside the System
// class template. That is ill-formed ("explicit specialization in
// non-namespace scope"); clang accepts it as an extension, GCC 14 rejects
// the whole header, so no TU reaching system.h compiled on Linux.
//
// This file is the TU the ubuntu CI job compiles with real g++
// (-fsyntax-only -pedantic-errors, see .github/workflows/ci.yml, and
// `make -C tests gcc-syntax` for the same command locally). It also runs
// as an ordinary test, because the interesting failure is not only that
// GCC says no. Deleting the specializations outright compiles fine and
// quietly changes what an empty system hears on a derived walk, so the
// cases below pin the dispatch the old clang build had.
//
// Deliberately std-only through <afterhours/ah.h>: no raylib, no Sokol, no
// fmt, no window. That is what lets a bare g++ on ubuntu take it.

#include <afterhours/ah.h>

#include <cstdio>

using namespace afterhours;

static int tests_run = 0;
static int tests_passed = 0;
static void check(bool cond, const char *expr, const char *file, int line) {
  tests_run++;
  if (cond)
    tests_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (%s:%d)\n", expr, file, line);
}
#define CHECK(expr) check((expr), #expr, __FILE__, __LINE__)

enum class GTag : TagId { Enemy = 1, Friendly = 2 };

struct Health : BaseComponent {
  int hp = 100;
};
struct Shield : BaseComponent {
  int hp = 5;
};
// Derived component, so the child path has something real to find.
struct BigHealth : Health {};

static void reset_world() {
  EntityHelper::delete_all_entities_NO_REALLY_I_MEAN_ALL();
}

// System<> matches every entity on both walks, and both walks call
// for_each_with. The derived half is the one a naive deletion breaks: the
// partial specialization on its own would call for_each_with_derived.
void test_empty_system_dispatch() {
  reset_world();
  auto &e = EntityHelper::createEntity();
  struct Empty : System<> {
    int plain = 0;
    int derived = 0;
    mutable int plain_const = 0;
    mutable int derived_const = 0;
    void for_each_with(Entity &, const float) override { plain++; }
    void for_each_with_derived(Entity &, const float) override { derived++; }
    void for_each_with(const Entity &, const float) const override {
      plain_const++;
    }
    void for_each_with_derived(const Entity &, const float) const override {
      derived_const++;
    }
  } system;
  SystemBase &base = system;
  base.for_each(e, 0.f);
  base.for_each_derived(e, 0.f);
  const SystemBase &cbase = system;
  cbase.for_each(e, 0.f);
  cbase.for_each_derived(e, 0.f);
  CHECK(system.plain == 2);
  CHECK(system.derived == 0);
  CHECK(system.plain_const == 2);
  CHECK(system.derived_const == 0);
}

// A tags-only system has an empty component list too, so it takes the same
// arms -- but the tag filter still gets its say first.
void test_tags_only_system_dispatch() {
  reset_world();
  auto &enemy = EntityHelper::createEntity();
  enemy.enableTag(GTag::Enemy);
  auto &friendly = EntityHelper::createEntity();
  friendly.enableTag(GTag::Friendly);
  struct Tagged : System<tags::All<GTag::Enemy>> {
    int plain = 0;
    int derived = 0;
    void for_each_with(Entity &, const float) override { plain++; }
    void for_each_with_derived(Entity &, const float) override { derived++; }
  } system;
  SystemBase &base = system;
  base.for_each(enemy, 0.f);
  base.for_each(friendly, 0.f);
  base.for_each_derived(enemy, 0.f);
  base.for_each_derived(friendly, 0.f);
  CHECK(system.plain == 2);
  CHECK(system.derived == 0);
}

// The non-empty arms are unchanged: every requested component has to be
// present, and the components arrive as themselves.
void test_component_system_unchanged() {
  reset_world();
  auto &both = EntityHelper::createEntity();
  both.addComponent<Health>().hp = 7;
  both.addComponent<Shield>();
  auto &health_only = EntityHelper::createEntity();
  health_only.addComponent<Health>();
  auto &neither = EntityHelper::createEntity();

  struct Pair : System<Health, Shield> {
    int calls = 0;
    int seen_hp = 0;
    mutable int const_calls = 0;
    void for_each_with(Entity &, Health &h, Shield &, const float) override {
      calls++;
      seen_hp = h.hp;
    }
    void for_each_with(const Entity &, const Health &, const Shield &,
                       const float) const override {
      const_calls++;
    }
  } pair;
  SystemBase &pbase = pair;
  pbase.for_each(both, 0.f);
  pbase.for_each(health_only, 0.f);
  pbase.for_each(neither, 0.f);
  const SystemBase &pcbase = pair;
  pcbase.for_each(both, 0.f);
  pcbase.for_each(neither, 0.f);
  CHECK(pair.calls == 1);
  CHECK(pair.seen_hp == 7);
  CHECK(pair.const_calls == 1);

}

// With components, a derived walk still goes to for_each_with_derived and
// finds a subclass where the plain walk does not.
void test_derived_walk_finds_subclass() {
  reset_world();
  auto &big = EntityHelper::createEntity();
  big.addComponent<BigHealth>().hp = 42;
  auto &plain_e = EntityHelper::createEntity();
  plain_e.addComponent<Health>();
  auto &neither = EntityHelper::createEntity();

  struct Walker : System<Health> {
    int plain = 0;
    int derived = 0;
    int derived_hp = 0;
    mutable int derived_const = 0;
    void for_each_with(Entity &, Health &, const float) override { plain++; }
    void for_each_with_derived(Entity &, Health &h, const float) override {
      derived++;
      if (h.hp == 42)
        derived_hp = h.hp;
    }
    void for_each_with_derived(const Entity &, const Health &,
                               const float) const override {
      derived_const++;
    }
  } system;
  SystemBase &base = system;
  base.for_each(big, 0.f);
  base.for_each(plain_e, 0.f);
  base.for_each_derived(big, 0.f);
  base.for_each_derived(plain_e, 0.f);
  base.for_each_derived(neither, 0.f);
  const SystemBase &cbase = system;
  cbase.for_each_derived(big, 0.f);
  cbase.for_each_derived(neither, 0.f);
  CHECK(system.plain == 1);   // the subclass is not an exact Health
  CHECK(system.derived == 2); // ...but the derived walk sees both
  CHECK(system.derived_hp == 42);
  CHECK(system.derived_const == 1);
}

int main() {
  printf("=== GCC conformance / empty-system dispatch (#602) ===\n\n");
  struct T {
    const char *n;
    void (*f)();
  };
  T tests[] = {
      {"empty_system_dispatch", test_empty_system_dispatch},
      {"tags_only_system_dispatch", test_tags_only_system_dispatch},
      {"component_system_unchanged", test_component_system_unchanged},
      {"derived_walk_finds_subclass", test_derived_walk_finds_subclass},
  };
  for (auto &t : tests) {
    printf("  %s\n", t.n);
    t.f();
  }
  printf("\n%d/%d checks passed\n", tests_passed, tests_run);
  return tests_passed == tests_run ? 0 : 1;
}
