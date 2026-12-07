
#include "ui_test_harness.h"

#include <cstdlib>

using namespace afterhours;
using namespace afterhours::ui;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

static std::size_t g_allocs = 0;
static bool g_counting = false;
void *operator new(std::size_t n) {
  if (g_counting)
    g_allocs++;
  return std::malloc(n);
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }

namespace {

struct TabRig {
  ImmTestHarness h;
  HandleTabbing<TestInputAction> tabbing;
  std::vector<Entity *> ents;

  TabRig() {
    EntityHelper::registerSingleton<UIContext<TestInputAction>>(
        h.context_entity());
    tabbing.context = &h.context();
  }

  // HandleTabbing re-fetches the context singleton every frame, and
  // registerSingleton refuses to overwrite, so retire this rig's
  // registration explicitly or the next rig reads a recycled entity.
  ~TabRig() {
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<UIContext<TestInputAction>>());
  }

  void frame(bool skip_middle = false, int count = 3) {
    using namespace afterhours::ui::imm;
    auto &ctx = h.context();
    h.begin_frame();
    ents.clear();
    auto first = button(ctx, mk(h.root(), 0), ComponentConfig{});
    ents.push_back(&first.ent());
    if (count > 1) {
      auto middle = button(ctx, mk(h.root(), 1),
                           ComponentConfig{}.with_skip_tabbing(skip_middle));
      ents.push_back(&middle.ent());
    }
    if (count > 2) {
      auto last = button(ctx, mk(h.root(), 2), ComponentConfig{});
      ents.push_back(&last.ent());
    }
    if (count > 3) {
      auto extra = button(ctx, mk(h.root(), 3), ComponentConfig{});
      ents.push_back(&extra.ent());
    }
    h.layout_only();
    run_tabbing();
  }

  void run_tabbing() {
    tabbing.once(.016f);
    for (Entity *e : ents)
      tabbing.for_each_with(*e, e->get<UIComponent>(), .016f);
  }

  void end_frame() { h.context().focused_ids.clear(); }

  std::vector<EntityID> expected_membership() {
    std::vector<EntityID> out;
    for (Entity *e : ents)
      if (can_be_focused(h.context(), *e))
        out.push_back(e->id);
    return out;
  }
};

}

TEST(unchanged_frames_rebuild_once_and_allocate_nothing) {
  TabRig rig;
  rig.frame();
  auto &ctx = rig.h.context();
  CHECK(ctx.focus_rebuild_count == 1);
  const std::vector<EntityID> want = rig.expected_membership();
  CHECK(ctx.focused_ids.ids == want);
  const std::size_t cap = ctx.focused_ids.capacity();
  rig.end_frame();

  std::size_t allocs = 0;
  for (int i = 0; i < 10; i++) {
    rig.frame();
    CHECK(ctx.focus_rebuild_count == 1);
    CHECK(ctx.focused_ids.ids == want);
    CHECK(ctx.focused_ids.capacity() == cap);
    if (i == 9) {
      ctx.focused_ids.clear();
      g_allocs = 0;
      g_counting = true;
      rig.tabbing.once(.016f);
      for (Entity *e : rig.ents)
        rig.tabbing.for_each_with(*e, e->get<UIComponent>(), .016f);
      g_counting = false;
      allocs = g_allocs;
    }
    rig.end_frame();
  }
  CHECK(allocs == 0);
}

TEST(edits_invalidate_and_membership_matches_the_walk) {
  TabRig rig;
  auto &ctx = rig.h.context();

  rig.frame(false);
  CHECK(ctx.focused_ids.ids == rig.expected_membership());
  const std::size_t after_first = ctx.focus_rebuild_count;
  rig.end_frame();

  rig.frame(true);
  CHECK(ctx.focus_rebuild_count == after_first + 1);
  CHECK(ctx.focused_ids.ids == rig.expected_membership());
  CHECK(!ctx.focused_ids.contains(rig.ents[1]->id));
  rig.end_frame();
  rig.frame(true);
  CHECK(ctx.focus_rebuild_count == after_first + 1);
  rig.end_frame();
  rig.frame(false);
  CHECK(ctx.focus_rebuild_count == after_first + 2);
  CHECK(ctx.focused_ids.ids == rig.expected_membership());
  rig.end_frame();

  rig.frame(false);
  rig.end_frame();
  const std::size_t before_manual = ctx.focus_rebuild_count;
  rig.ents[1]->addComponentIfMissing<SkipWhenTabbing>();
  rig.tabbing.once(.016f);
  for (Entity *e : rig.ents)
    rig.tabbing.for_each_with(*e, e->get<UIComponent>(), .016f);
  CHECK(ctx.focus_rebuild_count == before_manual + 1);
  CHECK(!ctx.focused_ids.contains(rig.ents[1]->id));
  rig.end_frame();
  rig.ents[1]->removeComponent<SkipWhenTabbing>();
  rig.tabbing.once(.016f);
  for (Entity *e : rig.ents)
    rig.tabbing.for_each_with(*e, e->get<UIComponent>(), .016f);
  CHECK(ctx.focused_ids.contains(rig.ents[1]->id));
  rig.end_frame();

  ctx.add_input_gate("block", [](EntityID) { return false; });
  rig.tabbing.once(.016f);
  for (Entity *e : rig.ents)
    rig.tabbing.for_each_with(*e, e->get<UIComponent>(), .016f);
  CHECK(ctx.focused_ids.empty());
  rig.end_frame();
  ctx.remove_input_gate("block");
  rig.tabbing.once(.016f);
  for (Entity *e : rig.ents)
    rig.tabbing.for_each_with(*e, e->get<UIComponent>(), .016f);
  CHECK(ctx.focused_ids.ids == rig.expected_membership());
  rig.end_frame();

  rig.frame(false, 4);
  CHECK(ctx.focused_ids.ids == rig.expected_membership());
  CHECK(ctx.focused_ids.size() == 4);
  rig.end_frame();
}

TEST(tab_navigation_is_identical_on_cached_frames) {
  TabRig rig;
  auto &ctx = rig.h.context();
  rig.frame();
  rig.end_frame();
  CHECK(ctx.focus_rebuild_count == 1);

  ctx.set_focus(rig.ents[0]->id);
  ctx.last_action = TestInputAction::WidgetNext;
  rig.frame();
  CHECK(ctx.focus_rebuild_count == 1);
  CHECK(ctx.has_focus(rig.ents[1]->id));
  rig.end_frame();

  ctx.last_action = TestInputAction::WidgetBack;
  rig.frame();
  CHECK(ctx.focus_rebuild_count == 1);
  CHECK(ctx.has_focus(rig.ents[0]->id));
  ctx.last_action = TestInputAction::None;
  rig.end_frame();
}

TEST(draw_only_tag_flip_invalidates_and_stops_tab_processing) {
  TabRig rig;
  auto &ctx = rig.h.context();
  rig.frame();
  rig.end_frame();
  CHECK(ctx.focus_rebuild_count == 1);

  // Baseline: Tab leaves the middle button on a replayed frame.
  ctx.set_focus(rig.ents[1]->id);
  ctx.last_action = TestInputAction::WidgetNext;
  rig.frame();
  CHECK(ctx.focus_rebuild_count == 1);
  CHECK(ctx.has_focus(rig.ents[2]->id));
  rig.end_frame();

  // Flip DrawOnly on the focused button: the rebuild frame must not
  // process its Tab, and neither may the replayed frame after it.
  ctx.set_focus(rig.ents[1]->id);
  rig.ents[1]->enableTag(UITag::DrawOnly);
  CHECK(!can_be_focused(ctx, *rig.ents[1]));
  ctx.last_action = TestInputAction::WidgetNext;
  rig.run_tabbing();
  CHECK(ctx.focus_rebuild_count == 2);
  CHECK(ctx.has_focus(rig.ents[1]->id));
  CHECK(ctx.focused_ids.ids == ctx.focus_order);
  rig.end_frame();

  ctx.last_action = TestInputAction::WidgetNext;
  rig.run_tabbing();
  CHECK(ctx.focus_rebuild_count == 2);
  CHECK(ctx.has_focus(rig.ents[1]->id));
  rig.end_frame();

  // Flip it back: rebuild, and Tab moves again.
  rig.ents[1]->disableTag(UITag::DrawOnly);
  ctx.last_action = TestInputAction::WidgetNext;
  rig.run_tabbing();
  CHECK(ctx.focus_rebuild_count == 3);
  CHECK(ctx.has_focus(rig.ents[2]->id));
  ctx.last_action = TestInputAction::None;
  rig.end_frame();
}

TEST(children_reorder_invalidates_and_reorders_tab_order) {
  TabRig rig;
  auto &ctx = rig.h.context();
  rig.frame();
  rig.end_frame();
  CHECK(ctx.focus_rebuild_count == 1);
  CHECK(ctx.focus_order ==
        std::vector<EntityID>(
            {rig.ents[0]->id, rig.ents[1]->id, rig.ents[2]->id}));

  // Swap the first and last buttons in the root's child list by hand:
  // parents and flags are unchanged, only sibling order moves.
  auto &children = rig.h.root().get<UIComponent>().children;
  auto first = std::find(children.begin(), children.end(), rig.ents[0]->id);
  auto last = std::find(children.begin(), children.end(), rig.ents[2]->id);
  CHECK(first != children.end());
  CHECK(last != children.end());
  std::iter_swap(first, last);

  rig.run_tabbing();
  CHECK(ctx.focus_rebuild_count == 2);
  CHECK(ctx.focus_order ==
        std::vector<EntityID>(
            {rig.ents[2]->id, rig.ents[1]->id, rig.ents[0]->id}));
  CHECK(ctx.focused_ids.ids == ctx.focus_order);
  rig.end_frame();

  // The new order replays, and Tab follows it.
  ctx.set_focus(rig.ents[2]->id);
  ctx.last_action = TestInputAction::WidgetNext;
  rig.run_tabbing();
  CHECK(ctx.focus_rebuild_count == 2);
  CHECK(ctx.has_focus(rig.ents[1]->id));
  ctx.last_action = TestInputAction::None;
  rig.end_frame();
}

TEST(exclusivity_gates_do_not_churn_the_cache) {
  TabRig rig;
  auto &ctx = rig.h.context();
  InputExclusivitySystem<TestInputAction> exclusivity;
  // The runner only visits tagged entities; mirror that filter here.
  auto run_exclusivity = [&] {
    exclusivity.once(.016f);
    for (Entity *e : rig.ents)
      if (e->hasTag(UITag::InputExclusivity))
        exclusivity.for_each_with(*e, e->get<UIComponent>(), .016f);
    exclusivity.after(.016f);
  };

  // Real frame order: HandleTabbing first, exclusivity after it.
  rig.frame();
  rig.ents[0]->enableTag(UITag::InputExclusivity);
  run_exclusivity();
  CHECK(ctx.has_input_gate(
      fmt::format("input_exclusivity_{}", rig.ents[0]->id)));
  rig.end_frame();

  // The gate lands, so this frame rebuilds with only the exclusive
  // subtree focusable.
  rig.frame();
  run_exclusivity();
  CHECK(ctx.focus_rebuild_count == 2);
  CHECK(ctx.focused_ids.ids == std::vector<EntityID>({rig.ents[0]->id}));
  const std::size_t gen_with_gate = ctx.focus_gates_gen;
  rig.end_frame();

  // Unchanged exclusivity must not bump the generation again: the
  // cache replays instead of rebuilding every frame.
  for (int i = 0; i < 3; i++) {
    rig.frame();
    run_exclusivity();
    CHECK(ctx.focus_gates_gen == gen_with_gate);
    CHECK(ctx.focus_rebuild_count == 2);
    CHECK(ctx.focused_ids.ids == std::vector<EntityID>({rig.ents[0]->id}));
    rig.end_frame();
  }

  // Dropping exclusivity removes the gate and the next frame rebuilds
  // back to the full set.
  rig.ents[0]->disableTag(UITag::InputExclusivity);
  rig.frame();
  run_exclusivity();
  CHECK(!ctx.has_input_gate(
      fmt::format("input_exclusivity_{}", rig.ents[0]->id)));
  rig.end_frame();
  rig.frame();
  CHECK(ctx.focused_ids.ids == rig.expected_membership());
  rig.end_frame();
}

TEST(gate_identity_readd_does_not_invalidate) {
  TabRig rig;
  auto &ctx = rig.h.context();
  rig.frame();
  rig.end_frame();
  CHECK(ctx.focus_rebuild_count == 1);

  ctx.add_input_gate("m", [](EntityID) { return true; }, 7);
  rig.run_tabbing();
  CHECK(ctx.focus_rebuild_count == 2);
  CHECK(ctx.focused_ids.ids == rig.expected_membership());
  rig.end_frame();

  // Same identity: the re-add is a no-op, the old gate stays, and the
  // cache replays (modal sync re-asserts its gate every frame).
  ctx.add_input_gate("m", [](EntityID) { return false; }, 7);
  rig.run_tabbing();
  CHECK(ctx.focus_rebuild_count == 2);
  CHECK(ctx.focused_ids.ids == rig.expected_membership());
  rig.end_frame();

  // A new identity replaces the gate and invalidates.
  ctx.add_input_gate("m", [](EntityID) { return false; }, 8);
  rig.run_tabbing();
  CHECK(ctx.focus_rebuild_count == 3);
  CHECK(ctx.focused_ids.empty());
  rig.end_frame();

  ctx.remove_input_gate("m");
  rig.run_tabbing();
  CHECK(ctx.focus_rebuild_count == 4);
  CHECK(ctx.focused_ids.ids == rig.expected_membership());
  rig.end_frame();
}

TEST(handle_tabbing_refetches_the_context_each_frame) {
  TabRig rig;
  rig.frame();
  UIContext<TestInputAction> stray;
  rig.tabbing.context = &stray;
  rig.tabbing.once(.016f);
  CHECK(rig.tabbing.context == &rig.h.context());
  rig.end_frame();
}

int main() { return ui_test::run_registered_tests("focus_cache_test"); }
