// The focusable ids live in a flat buffer that keeps its capacity, so a
// frame no longer pays a tree-node allocation per focusable widget.
// HandleTabbing still walks focusability every frame; only the container
// changed, so membership, order and Tab navigation must not.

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
  }

  // HandleTabbing fetches the context singleton, and registerSingleton
  // refuses to overwrite, so retire this rig's registration explicitly.
  ~TabRig() {
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<UIContext<TestInputAction>>());
  }

  void frame(bool skip_middle = false, int count = 3) {
    using namespace afterhours::ui::imm;
    auto &ctx = h.context();
    h.begin_frame();
    ents.clear();
    for (int i = 0; i < count; i++) {
      auto config = ComponentConfig{};
      if (i == 1)
        config = config.with_skip_tabbing(skip_middle);
      auto b = button(ctx, mk(h.root(), i), config);
      ents.push_back(&b.ent());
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

} // namespace

TEST(buffer_keeps_capacity_and_refills_without_allocating) {
  FocusedIdSet ids;
  for (EntityID id = 0; id < 242; id++)
    ids.insert(id);
  CHECK(ids.size() == 242);
  const std::size_t cap = ids.capacity();

  g_allocs = 0;
  g_counting = true;
  for (int frame = 0; frame < 10; frame++) {
    ids.clear();
    for (EntityID id = 0; id < 242; id++)
      ids.insert(id);
  }
  g_counting = false;
  CHECK(g_allocs == 0);
  CHECK(ids.capacity() == cap);
}

TEST(buffer_surface_matches_the_set_it_replaced) {
  FocusedIdSet ids;
  CHECK(ids.empty());
  ids.insert(3);
  ids.insert(3);
  ids.insert(1);
  CHECK(ids.size() == 2);
  CHECK(ids.contains(3) && ids.contains(1) && !ids.contains(2));
  // Insertion order, which is tab order at the one fill site.
  CHECK((ids.ids == std::vector<EntityID>{3, 1}));
  ids = {7};
  CHECK(ids.size() == 1 && ids.contains(7));
  ids.clear();
  CHECK(ids.empty());
}

TEST(membership_matches_the_walk_every_frame) {
  TabRig rig;
  auto &ctx = rig.h.context();

  rig.frame(false);
  CHECK(ctx.focused_ids.ids == rig.expected_membership());
  rig.end_frame();

  rig.frame(true);
  CHECK(ctx.focused_ids.ids == rig.expected_membership());
  CHECK(!ctx.focused_ids.contains(rig.ents[1]->id));
  rig.end_frame();

  rig.frame(false, 4);
  CHECK(ctx.focused_ids.ids == rig.expected_membership());
  CHECK(ctx.focused_ids.size() == 4);
  rig.end_frame();

  ctx.add_input_gate("block", [](EntityID) { return false; });
  rig.run_tabbing();
  CHECK(ctx.focused_ids.empty());
  rig.end_frame();
  ctx.remove_input_gate("block");
  rig.run_tabbing();
  CHECK(ctx.focused_ids.ids == rig.expected_membership());
  rig.end_frame();
}

TEST(tab_navigation_still_advances_and_returns) {
  TabRig rig;
  auto &ctx = rig.h.context();
  rig.frame();
  rig.end_frame();

  ctx.set_focus(rig.ents[0]->id);
  ctx.last_action = TestInputAction::WidgetNext;
  rig.frame();
  CHECK(ctx.has_focus(rig.ents[1]->id));
  rig.end_frame();

  ctx.last_action = TestInputAction::WidgetBack;
  rig.frame();
  CHECK(ctx.has_focus(rig.ents[0]->id));
  ctx.last_action = TestInputAction::None;
  rig.end_frame();
}

int main() { return ui_test::run_registered_tests("focus_cache_test"); }
