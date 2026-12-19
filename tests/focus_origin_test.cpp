// Focus records WHERE it was set, not just what holds it.
//
// puzzle added one focusable column and Tab stopped advancing. dump_ui says
// which widget has focus; nothing said what gave it focus, so finding the
// cause was guess-and-rebuild and they never found it.

#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using ui_test::ImmTestHarness;

TEST(focus_records_the_line_that_set_it) {
  ImmTestHarness h;
  h.context().set_focus(7);

  const std::string origin = h.context().focus_origin();
  CHECK(origin.find("focus_origin_test.cpp") != std::string::npos);
  CHECK(origin.find("Explicit") != std::string::npos);
}

TEST(focus_origin_names_the_source_kind) {
  ImmTestHarness h;
  h.context().set_focus(3, FocusSource::Pointer);
  CHECK(h.context().focus_origin().find("Pointer") != std::string::npos);
}

// A re-grab of the widget that already has focus is not news. try_to_grab runs
// every frame, so recording it would bury whatever actually moved focus.
TEST(re_setting_the_same_id_keeps_the_original_origin) {
  ImmTestHarness h;
  h.context().set_focus(11, FocusSource::Explicit);
  const std::string first = h.context().focus_origin();

  h.context().set_focus(11, FocusSource::Grab);
  CHECK(h.context().focus_origin() == first);
}

// Moving focus IS news, and the new writer is the one worth reporting.
TEST(moving_focus_records_the_new_writer) {
  ImmTestHarness h;
  h.context().set_focus(11, FocusSource::Explicit);
  h.context().set_focus(12, FocusSource::Grab);
  CHECK(h.context().focus_origin().find("Grab") != std::string::npos);
}

TEST(focus_never_set_says_so) {
  ImmTestHarness h;
  CHECK(h.context().focus_origin().find("never set") != std::string::npos);
}

// A ring painted at rest sits on whatever was focusable first, so an app opens
// with a box around a row nobody touched. 14 wm baselines had one.
TEST(nothing_is_ring_worthy_until_something_is_interacted_with) {
  ImmTestHarness h;
  CHECK(!h.context().has_interacted);

  // try_to_grab is the per-frame re-grab. It gives focus, but it is not intent.
  h.context().try_to_grab(7);
  CHECK(h.context().has_focus(7));
  CHECK(!h.context().has_interacted);
}

TEST(a_deliberate_focus_move_counts_as_interaction) {
  ImmTestHarness h;
  h.context().try_to_grab(7);
  CHECK(!h.context().has_interacted);

  h.context().set_focus(9, FocusSource::Explicit);
  CHECK(h.context().has_interacted);
}

// Focusing the widget the framework already grabbed -- a tray that happens
// to be first, driven by arrows -- is still the user's first interaction.
TEST(explicit_focus_on_the_grabbed_widget_counts_as_interaction) {
  ImmTestHarness h;
  h.context().try_to_grab(7);
  CHECK(!h.context().has_interacted);
  h.context().set_focus(7, FocusSource::Explicit);
  CHECK(h.context().has_interacted);
  CHECK(h.context().focus_visible());
}

TEST(pointer_focus_counts_too) {
  ImmTestHarness h;
  h.context().set_focus(3, FocusSource::Pointer);
  CHECK(h.context().has_interacted);
}

// :focus-visible: a ring is for keyboard users. A click already shows the
// user where their pointer is, so pointer-given focus draws no ring until
// focus next moves for a non-pointer reason.
TEST(pointer_focus_is_not_focus_visible_until_focus_moves_on) {
  ImmTestHarness h;
  h.context().set_focus(3, FocusSource::Pointer);
  CHECK(!h.context().focus_visible());
  h.context().set_focus(4, FocusSource::Explicit);
  CHECK(h.context().focus_visible());
  // A re-grab of the same widget does not rewrite the modality.
  h.context().set_focus(4, FocusSource::Grab);
  CHECK(h.context().focus_visible());
}

TEST(visual_focus_skips_pointer_focus_in_split_mode_only) {
  using namespace afterhours::ui::imm;
  ImmTestHarness h;
  auto &ctx = h.context();
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
      h.context_entity());
  h.begin_frame();
  auto a = button(ctx, mk(h.root(), 0),
                  ComponentConfig{}.with_size({pixels(100), pixels(40)}));
  auto b = button(ctx, mk(h.root(), 1),
                  ComponentConfig{}.with_size({pixels(100), pixels(40)}));
  h.layout_only();
  ComputeVisualFocusId<ui_test::TestInputAction> derive;
  ctx.set_focus(a.ent().id, FocusSource::Pointer);
  derive.for_each_with(h.context_entity(), ctx, 0.f);
  CHECK(ctx.visual_focus_id == ctx.ROOT);
  ctx.set_focus(b.ent().id, FocusSource::Explicit);
  derive.for_each_with(h.context_entity(), ctx, 0.f);
  CHECK(ctx.visual_focus_id == b.ent().id);
  // FollowsMostRecentInput drives the ring with the mouse on purpose; the
  // :focus-visible gate must not suppress it there.
  ctx.theme.highlight_mode = HighlightMode::FollowsMostRecentInput;
  ctx.set_focus(a.ent().id, FocusSource::Pointer);
  derive.for_each_with(h.context_entity(), ctx, 0.f);
  CHECK(ctx.visual_focus_id == a.ent().id);
}

// Grabbing a different widget is still the framework re-grabbing, not a user.
TEST(a_grab_onto_a_new_widget_is_still_not_interaction) {
  ImmTestHarness h;
  h.context().set_focus(4, FocusSource::Grab);
  CHECK(!h.context().has_interacted);
}


TEST(unconsumed_action_expires_at_next_ui_frame) {
  ImmTestHarness h;
  auto &ctx = h.context();
  ctx.last_action = ui_test::TestInputAction::MenuBack;
  BeginUIContextManager<ui_test::TestInputAction> begin;
  begin.for_each_with(h.context_entity(), ctx, .016f);
  CHECK(!ctx.pressed(ui_test::TestInputAction::MenuBack));
  ctx.defer([&ctx] { ctx.last_action = ui_test::TestInputAction::WidgetPress; });
  begin.for_each_with(h.context_entity(), ctx, .016f);
  CHECK(ctx.pressed(ui_test::TestInputAction::WidgetPress));
  ctx.last_action = ui_test::TestInputAction::MenuBack;
  ctx.reset();
  CHECK(!ctx.pressed(ui_test::TestInputAction::MenuBack));
}

TEST(config_skip_tabbing_tracks_each_frame_in_both_directions) {
  using namespace afterhours::ui::imm;
  ImmTestHarness h;
  auto &ctx = h.context();
  HandleTabbing<ui_test::TestInputAction> tabbing;
  tabbing.context = &ctx;
  for (int mode : {1, 0, 1, 2, 1, 0}) {
    h.begin_frame();
    auto first = button(ctx, mk(h.root(), 0), ComponentConfig{});
    auto config = ComponentConfig{};
    if (mode != 2)
      config.with_skip_tabbing(mode == 1);
    auto middle = button(ctx, mk(h.root(), 1), config);
    auto last = button(ctx, mk(h.root(), 2), ComponentConfig{});
    h.layout_only();
    const bool skip = mode == 1;
    CHECK(can_be_focused(ctx, middle.ent()) == !skip);

    ctx.focused_ids.clear();
    ctx.set_focus(first.ent().id);
    ctx.last_action = ui_test::TestInputAction::WidgetNext;
    for (Entity *e : {&first.ent(), &middle.ent(), &last.ent()})
      tabbing.for_each_with(*e, e->get<UIComponent>(), .016f);
    CHECK(ctx.has_focus(skip ? last.ent().id : middle.ent().id));
    CHECK(ctx.focused_ids.contains(middle.ent().id) == !skip);

    ctx.set_focus(last.ent().id);
    ctx.last_action = ui_test::TestInputAction::WidgetBack;
    for (Entity *e : {&first.ent(), &middle.ent(), &last.ent()})
      tabbing.for_each_with(*e, e->get<UIComponent>(), .016f);
    CHECK(ctx.has_focus(skip ? first.ent().id : middle.ent().id));
  }
}

TEST(manual_skip_tabbing_is_independent_of_config) {
  using namespace afterhours::ui::imm;
  for (bool manual_first : {false, true}) {
    ImmTestHarness h;
    const auto build = [&](bool skip) -> Entity & {
      h.begin_frame();
      auto result = button(h.context(), mk(h.root(), 0),
                           ComponentConfig{}.with_skip_tabbing(skip));
      h.layout_only();
      return result.ent();
    };
    Entity &entity = build(!manual_first);
    entity.addComponentIfMissing<SkipWhenTabbing>();
    for (bool skip : {true, false, true, false}) {
      CHECK(&build(skip) == &entity);
      CHECK(entity.has<SkipWhenTabbing>());
      CHECK(!can_be_focused(h.context(), entity));
    }
    build(true);
    entity.removeComponent<SkipWhenTabbing>();
    CHECK(!can_be_focused(h.context(), entity));
    build(false);
    CHECK(can_be_focused(h.context(), entity));
  }
}

TEST(an_automatic_regrab_keeps_the_last_modality) {
  ImmTestHarness h;
  h.context().set_focus(3, FocusSource::Pointer);
  h.context().set_focus(h.context().ROOT, FocusSource::Grab);
  h.context().try_to_grab(7);
  CHECK(h.context().has_focus(7));
  CHECK(!h.context().focus_visible());
}

TEST(without_initial_focus_nothing_is_focused_until_tab) {
  ImmTestHarness h;
  h.context().grab_initial_focus = false;
  h.context().try_to_grab(7);
  CHECK(h.context().has_focus(h.context().ROOT));

  h.context().last_action = ui_test::TestInputAction::WidgetNext;
  h.context().try_to_grab(7);
  CHECK(h.context().has_focus(7));
  CHECK(h.context().has_interacted);
  CHECK(!h.context().pressed(ui_test::TestInputAction::WidgetNext));
}

TEST(apply_flags_clears_skip_grid_snap_and_select_on_focus) {
  using namespace afterhours::ui::imm;
  ImmTestHarness h;
  auto &ctx = h.context();
  const auto build = [&](bool on) {
    h.begin_frame();
    return div(ctx, mk(h.root(), 0),
               ComponentConfig{}
                   .with_size({pixels(100), pixels(40)})
                   .with_skip_grid_snap(on)
                   .with_select_on_focus(on))
        .ent()
        .id;
  };
  const EntityID first = build(true);
  Entity &on = UICollectionHolder::getEntityForID(first).asE();
  CHECK(on.get<UIComponent>().skip_grid_snap);
  CHECK(on.has<SelectOnFocus>());
  CHECK(build(false) == first);
  Entity &off = UICollectionHolder::getEntityForID(first).asE();
  CHECK(!off.get<UIComponent>().skip_grid_snap);
  CHECK(!off.has<SelectOnFocus>());
}

int main() { return ui_test::run_registered_tests("focus origin tests"); }
