#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

TEST(empty_stack_is_todays_legacy_gates) {
  ui_test::ImmTestHarness h;
  CHECK(h.context().is_input_allowed(10));
  h.context().add_input_gate("legacy", [](EntityID id) { return id == 10; });
  CHECK(h.context().is_input_allowed(10));
  CHECK(!h.context().is_input_allowed(20));
}

TEST(pushed_gate_blocks_lower_layer_and_pop_restores) {
  ui_test::ImmTestHarness h;
  h.context().add_input_gate("legacy", [](EntityID) { return true; });
  auto token = h.context().push_input_gate(
      "overlay", [](EntityID id) { return id == 10; });
  CHECK(h.context().is_input_allowed(10));
  CHECK(!h.context().is_input_allowed(20));
  CHECK(h.context().pop_input_gate(token));
  CHECK(h.context().is_input_allowed(20));
  CHECK(!h.context().pop_input_gate(token));
}

TEST(nested_gates_are_lifo_and_named_gates_still_apply) {
  ui_test::ImmTestHarness h;
  // Named gates allow 10 and 20; the stack narrows from there.
  h.context().add_input_gate(
      "legacy", [](EntityID id) { return id == 10 || id == 20; });
  h.context().push_input_gate("a", [](EntityID id) { return id == 10; });
  h.context().push_input_gate("b", [](EntityID id) { return id == 20; });
  CHECK(h.context().input_gate_depth() == 2);
  CHECK(h.context().top_input_gate_name() == "b");
  // Top replaces the lower stack entry...
  CHECK(!h.context().is_input_allowed(10));
  CHECK(h.context().is_input_allowed(20));
  CHECK(!h.context().is_input_allowed(30));
  // ...but a named gate still vetoes what the top gate allows.
  h.context().add_input_gate("modal",
                             [](EntityID id) { return id != 20; });
  CHECK(!h.context().is_input_allowed(20));
  h.context().remove_input_gate("modal");
  CHECK(h.context().is_input_allowed(20));
  CHECK(h.context().pop_input_gate());
  CHECK(h.context().is_input_allowed(10));
  CHECK(!h.context().is_input_allowed(20));
}

TEST(null_gate_is_rejected_and_gate_changes_bump_the_generation) {
  ui_test::ImmTestHarness h;
  auto &ctx = h.context();
  using Gate = UIContext<ui_test::TestInputAction>::InputGate;
  const std::size_t gen0 = ctx.focus_gates_gen;

  CHECK(ctx.push_input_gate("null", Gate{}) == 0);
  CHECK(ctx.input_gate_depth() == 0);
  CHECK(ctx.focus_gates_gen == gen0);
  CHECK(ctx.is_input_allowed(10));
  auto scoped = ctx.scoped_input_gate("null", Gate{});
  CHECK(!scoped);
  CHECK(ctx.input_gate_depth() == 0);

  // A null named gate is skipped, not called.
  ctx.add_input_gate("null-named", Gate{});
  CHECK(ctx.is_input_allowed(10));
  ctx.remove_input_gate("null-named");

  // Re-baseline: named-gate add/remove may also bump the generation
  // (the focus-cache change counts them), so measure push/pop deltas
  // from here.
  const std::size_t gen_named = ctx.focus_gates_gen;
  const auto token =
      ctx.push_input_gate("a", [](EntityID) { return true; });
  CHECK(token != 0);
  CHECK(ctx.focus_gates_gen == gen_named + 1);
  CHECK(!ctx.pop_input_gate(token + 999));
  CHECK(ctx.focus_gates_gen == gen_named + 1);
  CHECK(ctx.pop_input_gate(token));
  CHECK(ctx.focus_gates_gen == gen_named + 2);

  ctx.push_input_gate("a", [](EntityID) { return true; });
  const std::size_t gen_before_reset = ctx.focus_gates_gen;
  ctx.reset();
  CHECK(ctx.input_gate_depth() == 0);
  CHECK(ctx.focus_gates_gen == gen_before_reset + 1);
}

TEST(pop_evicts_focus_the_lower_gate_excludes) {
  ui_test::ImmTestHarness h;
  auto &ctx = h.context();
  ctx.push_input_gate("a", [](EntityID id) { return id == 10; });
  ctx.push_input_gate("b", [](EntityID id) { return id == 20; });
  ctx.set_focus(20);
  ctx.set_hot(20);
  ctx.set_active(20);
  CHECK(ctx.pop_input_gate());
  CHECK(ctx.focus_id == ctx.ROOT);
  CHECK(ctx.hot_id == ctx.ROOT);
  CHECK(ctx.active_id == ctx.ROOT);
}

TEST(scoped_gate_pops_on_scope_exit_and_out_of_order_pop_keeps_top) {
  ui_test::ImmTestHarness h;
  auto outer = h.context().scoped_input_gate(
      "outer", [](EntityID id) { return id == 10; });
  {
    auto inner = h.context().scoped_input_gate(
        "inner", [](EntityID id) { return id == 20; });
    CHECK(h.context().is_input_allowed(20));
    outer.reset();
    CHECK(h.context().input_gate_depth() == 1);
    CHECK(h.context().is_input_allowed(20));
  }
  CHECK(h.context().input_gate_depth() == 0);
  CHECK(h.context().is_input_allowed(10));
}

TEST(entity_gate_allows_only_its_subtree) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto layer = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}.with_size({pixels(100), pixels(100)}));
  auto child = div(h.context(), mk(layer.ent(), 0),
                   ComponentConfig{}.with_size({pixels(50), pixels(50)}));
  auto outside = div(h.context(), mk(h.root(), 1),
                     ComponentConfig{}.with_size({pixels(100), pixels(100)}));
  auto guard = h.context().scoped_input_gate("layer", layer.ent().id);
  CHECK(h.context().is_input_allowed(layer.ent().id));
  CHECK(h.context().is_input_allowed(child.ent().id));
  CHECK(!h.context().is_input_allowed(outside.ent().id));
  CHECK(h.context().is_input_allowed(-1));
}

namespace {

// A press at (x, y): mouse down, just pressed, not dragged.
void press_at(UIContext<ui_test::TestInputAction> &ctx, float x, float y) {
  ctx.mouse.pos = input::MousePosition{x, y};
  ctx.mouse.left_down = true;
  ctx.mouse.just_pressed = true;
  ctx.mouse.just_released = false;
  ctx.mouse.press_moved = false;
  ctx.set_hot(ctx.ROOT);
  ctx.set_active(ctx.ROOT);
}

void release_mouse(UIContext<ui_test::TestInputAction> &ctx) {
  ctx.mouse.left_down = false;
  ctx.mouse.just_pressed = false;
  ctx.mouse.just_released = false;
}

// ResolveHitTarget then HandleClicks, contexts assigned directly: the
// singleton registry cannot be re-registered per harness.
void run_clicks(ui_test::ImmTestHarness &h) {
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &h.context();
  resolver.resolve();
  HandleClicks<ui_test::TestInputAction> clicks;
  clicks.context = &h.context();
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (!e || !e->has<UIComponent>() || !e->has<HasClickListener>())
      continue;
    clicks.for_each_with(*e, e->get<UIComponent>(),
                         e->get<HasClickListener>(), 0.f);
  }
}

void run_tabbing(ui_test::ImmTestHarness &h,
                 HandleTabbing<ui_test::TestInputAction> &tabbing) {
  h.context().focused_ids.clear();
  tabbing.once(.016f);
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (!e || !e->has<UIComponent>())
      continue;
    tabbing.for_each_with(*e, e->get<UIComponent>(), .016f);
  }
}

} // namespace

TEST(push_evicts_and_gated_out_widget_gets_no_click_tab_or_activation) {
  ui_test::ImmTestHarness h;
  auto &ctx = h.context();
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
      h.context_entity());
  HandleTabbing<ui_test::TestInputAction> tabbing;

  bool in1_fired = false, in2_fired = false, out_fired = false;
  h.begin_frame();
  auto layer = div(ctx, mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(200), pixels(200)})
                       .with_absolute_position(0.f, 0.f)
                       .with_debug_name("layer"));
  auto in1 = div(ctx, mk(layer.ent(), 0),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(80), pixels(24)})
                     .with_absolute_position(10.f, 10.f)
                     .with_debug_name("in1"));
  in1.ent().addComponentIfMissing<HasClickListener>(
      [&](Entity &) { in1_fired = true; });
  auto in2 = div(ctx, mk(layer.ent(), 1),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(80), pixels(24)})
                     .with_absolute_position(10.f, 50.f)
                     .with_debug_name("in2"));
  in2.ent().addComponentIfMissing<HasClickListener>(
      [&](Entity &) { in2_fired = true; });
  auto out = div(ctx, mk(h.root(), 1),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(80), pixels(24)})
                     .with_absolute_position(300.f, 10.f)
                     .with_debug_name("out"));
  out.ent().addComponentIfMissing<HasClickListener>(
      [&](Entity &) { out_fired = true; });
  h.layout_only();
  const EntityID in1_id = in1.ent().id, in2_id = in2.ent().id,
                 out_id = out.ent().id;

  run_tabbing(h, tabbing);
  CHECK(ctx.focus_order ==
        std::vector<EntityID>({in1_id, in2_id, out_id}));

  // Park focus, hot and active on the outside widget, then push the
  // layer gate: all three are evicted immediately.
  ctx.set_focus(out_id);
  ctx.set_hot(out_id);
  ctx.set_active(out_id);
  const std::size_t gen_before_push = ctx.focus_gates_gen;
  const auto token = ctx.push_input_gate("layer", layer.ent().id);
  CHECK(token != 0);
  CHECK(ctx.focus_gates_gen == gen_before_push + 1);
  CHECK(ctx.focus_id == ctx.ROOT);
  CHECK(ctx.hot_id == ctx.ROOT);
  CHECK(ctx.active_id == ctx.ROOT);

  // Keyboard activation cannot reach the gated-out widget.
  ctx.last_action = ui_test::TestInputAction::WidgetPress;
  run_clicks(h);
  CHECK(!out_fired);
  ctx.last_action = ui_test::TestInputAction::None;

  // Tab order is the layer only, wrapping inside it.
  run_tabbing(h, tabbing);
  CHECK(ctx.focus_order == std::vector<EntityID>({in1_id, in2_id}));
  CHECK(ctx.has_focus(in1_id));
  ctx.last_action = ui_test::TestInputAction::WidgetNext;
  run_tabbing(h, tabbing);
  CHECK(ctx.has_focus(in2_id));
  ctx.last_action = ui_test::TestInputAction::WidgetNext;
  run_tabbing(h, tabbing);
  CHECK(ctx.has_focus(in1_id));

  // Keyboard activation fires inside the gate.
  ctx.set_focus(in2_id);
  ctx.last_action = ui_test::TestInputAction::WidgetPress;
  run_clicks(h);
  CHECK(in2_fired);
  ctx.last_action = ui_test::TestInputAction::None;

  // A click on the gated-out widget hits nothing.
  const auto out_rect = out.ent().get<UIComponent>().rect();
  press_at(ctx, out_rect.x + out_rect.width * 0.5f,
           out_rect.y + out_rect.height * 0.5f);
  run_clicks(h);
  CHECK(!out_fired);
  CHECK(ctx.hot_id == ctx.ROOT);
  CHECK(ctx.active_id == ctx.ROOT);
  release_mouse(ctx);

  // A click inside fires and takes focus.
  const auto in1_rect = in1.ent().get<UIComponent>().rect();
  press_at(ctx, in1_rect.x + in1_rect.width * 0.5f,
           in1_rect.y + in1_rect.height * 0.5f);
  run_clicks(h);
  CHECK(in1_fired);
  CHECK(ctx.has_focus(in1_id));
  release_mouse(ctx);

  // Popping restores the outside widget to Tab and clicks.
  const std::size_t gen_before_pop = ctx.focus_gates_gen;
  CHECK(ctx.pop_input_gate(token));
  CHECK(ctx.focus_gates_gen == gen_before_pop + 1);
  run_tabbing(h, tabbing);
  CHECK(ctx.focus_order ==
        std::vector<EntityID>({in1_id, in2_id, out_id}));
  ctx.set_focus(in1_id);
  ctx.last_action = ui_test::TestInputAction::WidgetNext;
  run_tabbing(h, tabbing);
  ctx.last_action = ui_test::TestInputAction::WidgetNext;
  run_tabbing(h, tabbing);
  CHECK(ctx.has_focus(out_id));
  press_at(ctx, out_rect.x + out_rect.width * 0.5f,
           out_rect.y + out_rect.height * 0.5f);
  run_clicks(h);
  CHECK(out_fired);
  release_mouse(ctx);

  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
}

int main() { return ui_test::run_registered_tests("focus stack"); }
