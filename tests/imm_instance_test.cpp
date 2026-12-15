#include "ui_test_harness.h"

#include <stdexcept>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

// One call site, built twice under the same parent (R-060 / hanabi #596).
static std::pair<EntityID, EntityID> build_subtree(
    ui_test::ImmTestHarness &h, Entity &parent) {
  auto root_pair = mk(parent, 0);
  auto &root_ent = deref(root_pair).first;
  div(h.context(), root_pair,
      ComponentConfig{}.with_size({pixels(100), pixels(50)}));
  auto child_pair = mk(root_ent, 0);
  auto &child_ent = deref(child_pair).first;
  div(h.context(), child_pair,
      ComponentConfig{}.with_size({pixels(50), pixels(20)}));
  return {root_ent.id, child_ent.id};
}

static std::pair<EntityID, EntityID> build_instance(
    ui_test::ImmTestHarness &h, Entity &parent, EntityID key) {
  auto root_pair = mk_instance(parent, key);
  auto &root_ent = deref(root_pair).first;
  div(h.context(), root_pair,
      ComponentConfig{}.with_size({pixels(100), pixels(50)}));
  auto child_pair = mk(root_ent, 0);
  auto &child_ent = deref(child_pair).first;
  div(h.context(), child_pair,
      ComponentConfig{}.with_size({pixels(50), pixels(20)}));
  return {root_ent.id, child_ent.id};
}

TEST(mk_instance_gives_each_instance_its_own_entities) {
  ui_test::ImmTestHarness h;
  std::pair<EntityID, EntityID> a, b;
  for (int frame = 0; frame < 2; ++frame) {
    h.begin_frame();
    auto a2 = build_instance(h, h.root(), 1);
    auto b2 = build_instance(h, h.root(), 2);
    CHECK(a2.first != b2.first);
    CHECK(a2.second != b2.second);
    if (frame == 0) { a = a2; b = b2; }
    else { CHECK(a2 == a); CHECK(b2 == b); }
    h.layout_only();
  }
}

TEST(imm_scope_salts_a_whole_subtree_function) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  std::pair<EntityID, EntityID> a, b;
  { ImmScope scope(1); a = build_subtree(h, h.root()); }
  { ImmScope scope(2); b = build_subtree(h, h.root()); }
  CHECK(a.first != b.first);
  CHECK(a.second != b.second);
  h.layout_only();
}

TEST(single_unscoped_build_is_unchanged) {
  ui_test::ImmTestHarness h;
  EntityID first = -1;
  for (int frame = 0; frame < 2; ++frame) {
    h.begin_frame();
    auto built = build_subtree(h, h.root());
    if (frame == 0) first = built.first;
    else CHECK(built.first == first);
    h.layout_only();
  }
}

TEST(nested_scopes_compose_outermost_first) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  std::pair<EntityID, EntityID> a, b, outer_only;
  {
    ImmScope outer(1);
    CHECK(imm_instance_stack.size() == 1);
    {
      ImmScope inner(2);
      CHECK(imm_instance_stack.size() == 2);
      a = build_subtree(h, h.root());
    }
    CHECK(imm_instance_stack.size() == 1);
    {
      ImmScope inner(3);
      b = build_subtree(h, h.root());
    }
    CHECK(imm_instance_stack.size() == 1);
    outer_only = build_subtree(h, h.root());
  }
  CHECK(imm_instance_stack.empty());
  CHECK(a.first != b.first);
  CHECK(a.second != b.second);
  CHECK(a.first != outer_only.first);
  CHECK(b.first != outer_only.first);
  h.layout_only();
}

// Same call site as build_subtree's root mk but a different source line, so
// a distinct hash: exercises mk_keyed's key tracking under a scope salt.
static EntityID build_keyed(ui_test::ImmTestHarness &h, Entity &parent,
                            size_t key, bool *changed_out) {
  auto root_pair = mk_keyed(parent, 0, key, changed_out);
  auto &root_ent = deref(root_pair).first;
  div(h.context(), root_pair,
      ComponentConfig{}.with_size({pixels(100), pixels(50)}));
  return root_ent.id;
}

TEST(mk_keyed_under_scope_keeps_key_semantics_per_instance) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  EntityID e1, e2;
  {
    ImmScope s(1);
    bool changed = true;
    e1 = build_keyed(h, h.root(), 42, &changed);
    CHECK(!changed); // first sighting of the slot: no history to change from
  }
  {
    ImmScope s(2);
    bool changed = true;
    e2 = build_keyed(h, h.root(), 42, &changed);
    CHECK(!changed);
  }
  CHECK(e1 != e2);
  {
    // Same scope, new key: the same entity, with the change reported.
    ImmScope s(1);
    bool changed = false;
    EntityID e3 = build_keyed(h, h.root(), 43, &changed);
    CHECK(e3 == e1);
    CHECK(changed);
  }
  h.layout_only();
  h.begin_frame();
  {
    // Same scope and key next frame: stable entity, no spurious change.
    ImmScope s(1);
    bool changed = true;
    EntityID e4 = build_keyed(h, h.root(), 43, &changed);
    CHECK(e4 == e1);
    CHECK(!changed);
  }
  h.layout_only();
}

TEST(exception_inside_scope_restores_the_stack) {
  CHECK(imm_instance_stack.empty());
  try {
    ImmScope outer(1);
    CHECK(imm_instance_stack.size() == 1);
    try {
      ImmScope inner(2);
      CHECK(imm_instance_stack.size() == 2);
      throw std::runtime_error("boom");
    } catch (const std::runtime_error &) {
      CHECK(imm_instance_stack.size() == 1);
    }
    throw std::runtime_error("boom2");
  } catch (const std::runtime_error &) {
  }
  CHECK(imm_instance_stack.empty());
  // The registry is still usable after the unwind.
  ui_test::ImmTestHarness h;
  h.begin_frame();
  {
    ImmScope s(5);
    auto built = build_subtree(h, h.root());
    (void)built;
  }
  CHECK(imm_instance_stack.empty());
  h.layout_only();
}

TEST(sequential_contexts_do_not_leak_scope) {
  {
    ui_test::ImmTestHarness h1;
    h1.begin_frame();
    {
      ImmScope s(1);
      auto a = build_instance(h1, h1.root(), 7);
      (void)a;
    }
    CHECK(imm_instance_stack.empty());
    h1.layout_only();
  }
  // First context fully torn down: no scope may survive into the next build.
  CHECK(imm_instance_stack.empty());
  ui_test::ImmTestHarness h2;
  CHECK(imm_instance_stack.empty());
  EntityID first = -1;
  for (int frame = 0; frame < 2; ++frame) {
    h2.begin_frame();
    auto built = build_subtree(h2, h2.root());
    if (frame == 0) first = built.first;
    else CHECK(built.first == first);
    h2.layout_only();
  }
}

TEST(open_scope_salts_every_context_built_inside_it) {
  // Failure-mode documentation for the header's build assumption: the stack
  // is process-global, so a scope opened for one context's build also salts a
  // second context built inside the same C++ scope. Interleaved builds are
  // unsupported: close every scope before switching contexts.
  ui_test::ImmTestHarness h1;
  ui_test::ImmTestHarness h2;
  h1.begin_frame();
  h2.begin_frame();
  auto plain = build_subtree(h2, h2.root());
  {
    ImmScope scope(11);
    CHECK(imm_instance_stack.size() == 1);
    auto a = build_subtree(h1, h1.root());
    // Still size 1 while building the second context: no per-context stack.
    CHECK(imm_instance_stack.size() == 1);
    auto salted = build_subtree(h2, h2.root());
    CHECK(salted.first != plain.first);
    (void)a;
    h1.layout_only();
    h2.layout_only();
  }
  CHECK(imm_instance_stack.empty());
}

int main() { return ui_test::run_registered_tests("imm instance"); }
