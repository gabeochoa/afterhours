
#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/systems.h>
#include <afterhours/src/plugins/ui/utilities.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

// These tests drive the real utilities wiring (make_layout_systems /
// make_post_layout_systems through run_systems_on_ui_entities), not a
// hand-rolled pair of RunAutoLayout calls: the gated pass, its scroll
// re-measure, and its generation acknowledgement only exist in that wiring.

// The harness context entity dies with the harness, so its singleton
// registration must not outlive the test: a stale registration makes the
// next registerSingleton fail and leaves systems reading a dead context.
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

TEST(gated_pass_relayouts_every_root) {
  ImmTestHarness h;
  ContextSingleton singletons(h);
  auto first = build_flow_pair(h, h.root(), 0);
  Entity &root2 = add_root(h, 400.f, 300.f);
  auto second = build_flow_pair(h, root2, 0);

  run_layout_phase();
  CHECK_APPROX(first.b.cmp().rect().y, 50.f);
  CHECK_APPROX(second.b.cmp().rect().y, 50.f);
  CHECK(!layout_is_stale());

  // Post-layout mutation on both roots. Whichever root the gated pass
  // visits first must not acknowledge the generation for the other.
  first.a.cmp().set_desired_height(pixels(90));
  first.a.cmp().invalidate_layout();
  second.a.cmp().set_desired_height(pixels(90));
  second.a.cmp().invalidate_layout();
  CHECK(layout_is_stale());
  // Repeated invalidations collapse into the one outstanding generation.
  CHECK(layout_generation() == laid_out_generation() + 1);

  run_post_layout_phase();
  CHECK_APPROX(first.a.cmp().rect().height, 90.f);
  CHECK_APPROX(first.b.cmp().rect().y, 90.f);
  CHECK_APPROX(second.a.cmp().rect().height, 90.f);
  CHECK_APPROX(second.b.cmp().rect().y, 90.f);
  CHECK(!layout_is_stale());
}

TEST(no_invalidate_defers_until_scope_less_invalidate) {
  ImmTestHarness h;
  ContextSingleton singletons(h);
  auto pair = build_flow_pair(h, h.root(), 0);

  run_layout_phase();
  // A setter marks size_dirty, but dirty alone does not owe a generation:
  // the gated pass stays a no-op and the stale signal stays clear.
  pair.a.cmp().set_desired_height(pixels(90));
  CHECK(pair.a.cmp().size_dirty);
  run_post_layout_phase();
  CHECK_APPROX(pair.b.cmp().rect().y, 50.f);
  CHECK(!layout_is_stale());

  h.context().invalidate_layout();
  CHECK(h.context().layout_is_stale());
  run_post_layout_phase();
  CHECK_APPROX(pair.b.cmp().rect().y, 90.f);
  CHECK(!h.context().layout_is_stale());
}

struct ScopedScene {
  ElementResult b;
  ElementResult c;
  ElementResult overlay;
};

static ScopedScene build_scoped_scene(ImmTestHarness &h) {
  auto host = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}.with_size({pixels(200), pixels(200)}));
  div(h.context(), mk(host.ent(), 0),
      ComponentConfig{}.with_size({pixels(200), pixels(50)}));
  auto b = div(h.context(), mk(host.ent(), 1),
               ComponentConfig{}.with_size({pixels(200), pixels(30)}));
  auto c = div(h.context(), mk(host.ent(), 2),
               ComponentConfig{}.with_size({pixels(200), pixels(30)}));
  auto overlay = div(h.context(), mk(host.ent(), 3),
                     ComponentConfig{}
                         .with_size({pixels(10), pixels(10)})
                         .with_absolute_position(0.f, 0.f));
  return {b, c, overlay};
}

TEST(setter_change_cannot_hide_behind_scoped_absolute) {
  ImmTestHarness h;
  ContextSingleton singletons(h);
  auto scene = build_scoped_scene(h);

  run_layout_phase();
  CHECK_APPROX(scene.c.cmp().rect().y, 80.f);

  // Flow sibling grows through a setter, absolute overlay invalidates.
  // The scoped fast path (all dirty absolute) must not run: the setter
  // marked the flow widget dirty, so the dirty set is not all-absolute.
  scene.b.cmp().set_desired_height(pixels(90));
  scene.overlay.cmp().invalidate_layout();
  run_post_layout_phase();
  CHECK_APPROX(scene.c.cmp().rect().y, 140.f);
  CHECK(!layout_is_stale());
}

TEST(scope_less_invalidate_forces_full_layout) {
  ImmTestHarness h;
  ContextSingleton singletons(h);
  auto scene = build_scoped_scene(h);

  run_layout_phase();
  CHECK_APPROX(scene.c.cmp().rect().y, 80.f);

  // Direct field write: no setter, no dirty mark on the flow widget. The
  // only dirty widget is the absolute overlay, so a scoped pass would
  // miss the flow change and still mark the frame fresh. The scope-less
  // invalidation must refuse the shortcut.
  scene.b.cmp().desired[Axis::Y] = pixels(90);
  scene.overlay.cmp().invalidate_layout();
  invalidate_layout();
  run_post_layout_phase();
  CHECK_APPROX(scene.c.cmp().rect().y, 140.f);
  CHECK(!layout_is_stale());
}

TEST(gated_relayout_remeasures_scroll_views_same_frame) {
  ImmTestHarness h;
  ContextSingleton singletons(h);
  auto view = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size({pixels(200), pixels(200)})
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_flex_direction(FlexDirection::Column));
  std::vector<ElementResult> rows;
  for (int i = 0; i < 4; i++)
    rows.push_back(div(h.context(), mk(view.ent(), i),
                       ComponentConfig{}.with_size({pixels(200), pixels(100)})));

  run_layout_phase();
  auto &sv = view.ent().get<HasScrollView>();
  CHECK_APPROX(sv.content_size.y, 400.f);
  sv.scroll_offset.y = 250.f;
  sv.scroll_target.y = 250.f;
  sv.last_eased_offset.y = 250.f;

  // Content shrinks post-layout; the gated relayout must re-measure and
  // clamp before render, not leave the offset past the new extent.
  rows[0].cmp().set_desired_height(pixels(10));
  rows[0].cmp().invalidate_layout();
  run_post_layout_phase();
  CHECK_APPROX(sv.content_size.y, 310.f);
  CHECK_APPROX(sv.scroll_offset.y, 110.f);
  CHECK(!layout_is_stale());
}

int main() { return ui_test::run_registered_tests("layout_invalidate"); }
