
#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/systems.h>
#include <afterhours/src/plugins/ui/utilities.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

// Generation acknowledgement, driven through the real utilities wiring
// (make_layout_systems / make_post_layout_systems): a RunAutoLayout pass
// issues one stamp for every root it lays out and acknowledges it once,
// scoped relayouts stamp only their subtrees, and on-demand layouts
// stamp without acknowledging.

struct ContextSingleton {
  explicit ContextSingleton(ImmTestHarness &h) {
    EntityHelper::registerSingleton<UIContext<TestInputAction>>(
        h.context_entity());
    if (!EntityHelper::has_singleton<UIEntityMappingCache>()) {
      Entity &e = EntityHelper::createPermanentEntity();
      e.addComponent<UIEntityMappingCache>();
      EntityHelper::registerSingleton<UIEntityMappingCache>(e);
    }
    if (!EntityHelper::has_singleton<input::InputCollector>()) {
      input::add_singleton_components(EntityHelper::createPermanentEntity(),
                                      default_keymap<TestInputAction>());
    }
    if (!EntityHelper::has_singleton<DragGroupState>()) {
      Entity &e = EntityHelper::createPermanentEntity();
      e.addComponent<DragGroupState>();
      EntityHelper::registerSingleton<DragGroupState>(e);
    }
  }
  ~ContextSingleton() {
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<UIContext<TestInputAction>>());
  }
};

static void run_layout_phase() {
  auto systems = make_layout_systems<TestInputAction>();
  run_systems_on_ui_entities(systems, 0.f);
}

static void run_post_layout_phase() {
  auto systems = make_post_layout_systems<TestInputAction>();
  run_systems_on_ui_entities(systems, 0.f);
}

static Entity &add_root(ImmTestHarness &h, float w, float height) {
  Entity &root = h.coll.createEntity();
  root.addComponent<UIComponent>(root.id);
  root.addComponent<AutoLayoutRoot>();
  root.get<UIComponent>().set_desired_width(pixels(w));
  root.get<UIComponent>().set_desired_height(pixels(height));
  return root;
}

struct FlowPair {
  ElementResult a;
  ElementResult b;
};

static FlowPair build_flow_pair(ImmTestHarness &h, Entity &root,
                                EntityID host_key) {
  auto host = div(h.context(), mk(root, host_key),
                  ComponentConfig{}.with_size({pixels(200), pixels(200)}));
  auto a = div(h.context(), mk(host.ent(), 0),
               ComponentConfig{}.with_size({pixels(200), pixels(50)}));
  auto b = div(h.context(), mk(host.ent(), 1),
               ComponentConfig{}.with_size({pixels(200), pixels(30)}));
  return {a, b};
}

TEST(one_pass_stamps_every_root_with_one_generation) {
  ImmTestHarness h;
  ContextSingleton singletons(h);
  auto first = build_flow_pair(h, h.root(), 0);
  Entity &root2 = add_root(h, 400.f, 300.f);
  auto second = build_flow_pair(h, root2, 0);

  CHECK(first.a.cmp().laid_out_generation == 0);
  run_layout_phase();

  const auto pass_gen = laid_out_generation();
  CHECK(pass_gen != 0);
  CHECK(!layout_is_stale());
  // Per-root increments would leave the second root one generation ahead.
  CHECK(first.a.cmp().laid_out_generation == pass_gen);
  CHECK(first.b.cmp().laid_out_generation == pass_gen);
  CHECK(second.a.cmp().laid_out_generation == pass_gen);
  CHECK(second.b.cmp().laid_out_generation == pass_gen);

  const auto read_gen = first.a.cmp().laid_out_generation;
  first.a.cmp().set_desired_height(pixels(90));
  first.a.cmp().invalidate_layout();
  CHECK(layout_is_stale());
  CHECK(!laid_out_since(first.a.cmp(), read_gen));

  run_post_layout_phase();
  CHECK(laid_out_since(first.a.cmp(), read_gen));
  CHECK(first.a.cmp().laid_out_generation == laid_out_generation());
  CHECK(first.a.cmp().laid_out_generation > read_gen);
  CHECK(!layout_is_stale());
  CHECK_APPROX(first.a.cmp().rect().height, 90.f);

  // The next pass issues the next generation, again for every root.
  const auto second_gen = laid_out_generation();
  run_layout_phase();
  CHECK(laid_out_generation() > second_gen);
  CHECK(second.a.cmp().laid_out_generation == laid_out_generation());
}

TEST(never_laid_out_widget_reads_as_zero_despite_fresh_global_signal) {
  ImmTestHarness h;
  ContextSingleton singletons(h);
  auto host = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}.with_size({pixels(200), pixels(200)}));
  auto a = div(h.context(), mk(host.ent(), 0),
               ComponentConfig{}.with_size({pixels(200), pixels(50)}));
  run_layout_phase();
  CHECK(a.cmp().laid_out_generation != 0);

  auto fresh = div(h.context(), mk(host.ent(), 1),
                   ComponentConfig{}.with_size({pixels(200), pixels(30)}));
  CHECK(fresh.cmp().laid_out_generation == 0);
  CHECK(!layout_is_stale());
  CHECK(laid_out_since(fresh.cmp(), 0) == false);

  run_layout_phase();
  CHECK(fresh.cmp().laid_out_generation != 0);
  CHECK(fresh.cmp().laid_out_generation == a.cmp().laid_out_generation);
  CHECK(laid_out_since(fresh.cmp(), 0));
}

TEST(scoped_relayout_stamps_only_its_subtree) {
  ImmTestHarness h;
  ContextSingleton singletons(h);
  auto host = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}.with_size({pixels(200), pixels(200)}));
  auto flow = div(h.context(), mk(host.ent(), 0),
                  ComponentConfig{}.with_size({pixels(200), pixels(50)}));
  auto overlay = div(h.context(), mk(host.ent(), 1),
                     ComponentConfig{}
                         .with_size({pixels(10), pixels(10)})
                         .with_absolute_position(0.f, 0.f));
  auto overlay_child =
      div(h.context(), mk(overlay.ent(), 0),
          ComponentConfig{}.with_size({pixels(5), pixels(5)}));

  run_layout_phase();
  const auto flow_gen = flow.cmp().laid_out_generation;
  const auto overlay_gen = overlay.cmp().laid_out_generation;
  CHECK(flow_gen != 0);
  CHECK(flow_gen == overlay_gen);

  // Only the absolute overlay changes: the gated pass takes the scoped
  // path and must stamp the overlay subtree with the new generation
  // while the flow sibling keeps the old one.
  overlay.cmp().set_desired_height(pixels(40));
  overlay.cmp().invalidate_layout();
  run_post_layout_phase();

  CHECK_APPROX(overlay.cmp().rect().height, 40.f);
  CHECK(overlay.cmp().laid_out_generation > overlay_gen);
  CHECK(overlay_child.cmp().laid_out_generation ==
        overlay.cmp().laid_out_generation);
  CHECK(flow.cmp().laid_out_generation == flow_gen);
  CHECK(laid_out_since(overlay.cmp(), overlay_gen));
  CHECK(!laid_out_since(flow.cmp(), flow_gen));
  CHECK(!layout_is_stale());
}

TEST(on_demand_layout_stamps_without_acknowledging) {
  ImmTestHarness h;
  ContextSingleton singletons(h);
  auto pair = build_flow_pair(h, h.root(), 0);

  // layout_only drives AutoLayout::autolayout directly, outside a pass.
  h.layout_only();
  const auto on_demand_gen = pair.a.cmp().laid_out_generation;
  CHECK(on_demand_gen != 0);
  CHECK(pair.b.cmp().laid_out_generation == on_demand_gen);
  // No pass has acknowledged anything yet.
  CHECK(laid_out_generation() < on_demand_gen);

  // An on-demand relayout issues a new stamp for its tree but leaves the
  // global acknowledgement (and a pending invalidation) to the pass.
  pair.a.cmp().set_desired_height(pixels(90));
  pair.a.cmp().invalidate_layout();
  CHECK(layout_is_stale());
  h.layout_only();
  CHECK(pair.a.cmp().laid_out_generation > on_demand_gen);
  CHECK(laid_out_since(pair.a.cmp(), on_demand_gen));
  CHECK(layout_is_stale());

  run_layout_phase();
  CHECK(!layout_is_stale());
  CHECK(pair.a.cmp().laid_out_generation == laid_out_generation());
}

TEST(scroll_anchor_generation_tracks_the_pinned_child) {
  ImmTestHarness h;
  ContextSingleton singletons(h);
  auto view = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size({pixels(200), pixels(100)})
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_flex_direction(FlexDirection::Column));
  std::vector<ElementResult> rows;
  for (int i = 0; i < 6; i++)
    rows.push_back(div(h.context(), mk(view.ent(), i),
                       ComponentConfig{}.with_size({pixels(200), pixels(50)})));
  auto &sv = view.ent().get<HasScrollView>();
  sv.anchor_scroll = true;

  run_layout_phase();
  CHECK(sv.anchor_child == rows[0].id());
  CHECK(sv.anchor_generation == rows[0].cmp().laid_out_generation);
  CHECK(sv.anchor_generation != 0);
  CHECK(!sv.anchor_relaid_out(rows[0].id(), rows[0].cmp().laid_out_generation));

  // Scroll so row 2 is at the top, then grow row 0 above the fold. The
  // anchor must follow row 2 by the growth, and its generation must
  // advance to the stamp of the layout that moved it.
  sv.scroll_offset.y = 100.f;
  sv.scroll_target.y = 100.f;
  sv.last_eased_offset.y = 100.f;
  run_layout_phase();
  CHECK(sv.anchor_child == rows[2].id());
  const auto pinned_gen = sv.anchor_generation;
  CHECK(pinned_gen == rows[2].cmp().laid_out_generation);

  rows[0].cmp().set_desired_height(pixels(90));
  rows[0].cmp().invalidate_layout();
  run_post_layout_phase();
  CHECK_APPROX(sv.scroll_offset.y, 140.f);
  CHECK(sv.anchor_child == rows[2].id());
  CHECK(sv.anchor_generation == rows[2].cmp().laid_out_generation);
  CHECK(sv.anchor_generation > pinned_gen);
  CHECK(!sv.anchor_relaid_out(rows[2].id(), rows[2].cmp().laid_out_generation));
}

int main() { return ui_test::run_registered_tests("layout_gen_ack"); }
