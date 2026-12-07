#include "ui_test_harness.h"

#include <algorithm>
#include <tuple>

#include <afterhours/src/plugins/ui_motion.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

static bool alive(ImmTestHarness &h, EntityID id) {
  (void)h;
  return UICollectionHolder::getEntityForID(id).valid();
}

static Entity &ent(EntityID id) {
  return UICollectionHolder::getEntityForIDEnforce(id);
}

static void advance_tracks(ImmTestHarness &h, float dt) {
  h.coll.merge_entity_arrays();
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<motion::HasTracks>())
      e->get<motion::HasTracks>().advance(motion::scaled_dt(dt));
}

static void present_exiting(ImmTestHarness &h) {
  ui_motion::PresentExitingWidgets<UIContext<ui_test::TestInputAction>> sys;
  h.coll.merge_entity_arrays();
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<HasExitPresence>())
      sys.for_each_with(*e, e->get<HasExitPresence>(), 0.f);
}

static ComponentConfig row_config() {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(120), pixels(40)})
      .with_debug_name("exit_row")
      .with(ui_motion::on_appear(
          {.opacity = {0.f, 1.f}},
          motion::Timeline{.keys = {{0.f, 0.f}, {0.2f, 1.f}}}))
      .with(ui_motion::on_exit(
          {.opacity = 0.f},
          motion::Timeline{.keys = {{0.f, 0.f}, {0.3f, 1.f}}}));
}

static void exit_frame(ImmTestHarness &h) {
  h.begin_frame();
  advance_tracks(h, 0.1f);
  present_exiting(h);
  h.layout_only();
  imm::retire_unbuilt_ui_elements();
  h.coll.cleanup();
}

TEST(exit_runs_to_completion_then_widget_is_gone) {
  ui_motion::register_bridge<UIContext<ui_test::TestInputAction>>();
  ImmTestHarness h;
  auto built = div(h.context(), mk(h.root(), 0), row_config());
  const EntityID id = built.ent().id;
  auto child = div(h.context(), mk(built.ent(), 0),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(40), pixels(20)})
                       .with_debug_name("exit_child"));
  const EntityID child_id = child.ent().id;
  h.layout_only();
  CHECK(h.find("exit_row") != nullptr);
  CHECK_APPROX(ent(id).get<HasOpacity>().value, 0.f);

  bool saw_mid_exit = false;
  for (int i = 0; i < 20 && alive(h, id); i++) {
    exit_frame(h);
    if (!alive(h, id))
      break;
    CHECK(h.find("exit_row")->was_rendered_to_screen);
    const float opacity = ent(id).get<HasOpacity>().value;
    if (opacity > 0.05f && opacity < 0.95f)
      saw_mid_exit = true;
  }
  CHECK(saw_mid_exit);
  CHECK(!alive(h, id));
  CHECK(!alive(h, child_id));
}

TEST(instant_motion_retires_without_exit_frames) {
  ui_motion::register_bridge<UIContext<ui_test::TestInputAction>>();
  ImmTestHarness h;
  auto built = div(h.context(), mk(h.root(), 0), row_config());
  const EntityID id = built.ent().id;
  h.layout_only();
  motion::set_instant(true);
  exit_frame(h);
  exit_frame(h);
  motion::set_instant(false);
  CHECK(!alive(h, id));
}

static EntityID build_row(ImmTestHarness &h) {
  return div(h.context(), mk(h.root(), 0), row_config()).ent().id;
}

TEST(rebuild_mid_exit_cancels_it) {
  ui_motion::register_bridge<UIContext<ui_test::TestInputAction>>();
  ImmTestHarness h;
  const EntityID id = build_row(h);
  h.layout_only();
  exit_frame(h);
  CHECK(alive(h, id));
  h.begin_frame();
  build_row(h);
  imm::retire_unbuilt_ui_elements();
  h.coll.cleanup();
  CHECK(alive(h, id));
  CHECK(!ent(id).has<HasExitPresence>());
  CHECK(!ent(id).get<ui_motion::HasMotionState>().exiting);
}

TEST(retained_exit_row_is_drawn_mid_exit_and_not_after_completion) {
  ui_motion::register_bridge<UIContext<ui_test::TestInputAction>>();
  ImmTestHarness h;
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
      h.context_entity());
  auto built = div(h.context(), mk(h.root(), 0),
                   row_config().with_custom_background(Color{200, 90, 40, 255}));
  const EntityID id = built.ent().id;
  h.layout_only();
  // Production clears the queue at frame start (BeginUIContextManager); the
  // build above queued the row, so drop that or a stale command would draw
  // it even if exit presentation never queued it again.
  h.context().render_cmds.clear();

  exit_frame(h);
  exit_frame(h);
  exit_frame(h);
  CHECK(alive(h, id));
  const bool queued_mid_exit =
      std::any_of(h.context().render_cmds.begin(), h.context().render_cmds.end(),
                  [&](const RenderInfo &cmd) { return cmd.id == id; });
  CHECK(queued_mid_exit);
  bool drawn_mid_exit = false;
  for (const auto &call : h.render())
    drawn_mid_exit = drawn_mid_exit || call.entity_id == id;
  CHECK(drawn_mid_exit);

  for (int i = 0; i < 20 && alive(h, id); i++)
    exit_frame(h);
  CHECK(!alive(h, id));
  h.context().render_cmds.clear();
  present_exiting(h);
  bool drawn_after_completion = false;
  for (const auto &call : h.render())
    drawn_after_completion = drawn_after_completion || call.entity_id == id;
  CHECK(!drawn_after_completion);
}

static float opacity_of(EntityID id) {
  Entity &e = ent(id);
  return e.has<HasOpacity>() ? e.get<HasOpacity>().value : 1.f;
}

static void press_at(ImmTestHarness &h, float x, float y) {
  auto &ctx = h.context();
  ctx.mouse.pos = input::MousePosition{x, y};
  ctx.mouse.left_down = true;
  ctx.mouse.just_pressed = true;
  ctx.mouse.press_moved = false;
  ctx.set_hot(ctx.ROOT);
  ctx.set_active(ctx.ROOT);
}

// ResolveHitTarget then HandleClicks, in production order, with the context
// assigned directly (once() would look it up as a singleton).
static void run_clicks(ImmTestHarness &h) {
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &h.context();
  resolver.resolve();
  HandleClicks<ui_test::TestInputAction> sys;
  sys.context = &h.context();
  for (const auto &e : h.coll.get_entities()) {
    if (!e || !e->has<UIComponent>() || !e->has<HasClickListener>())
      continue;
    sys.for_each_with(*e, e->get<UIComponent>(), e->get<HasClickListener>(),
                      0.f);
  }
}

static bool clicked(EntityID id) {
  return ent(id).has<HasClickListener>() &&
         ent(id).get<HasClickListener>().down;
}

TEST(exiting_subtree_takes_no_clicks_or_focus) {
  ui_motion::register_bridge<UIContext<ui_test::TestInputAction>>();
  ImmTestHarness h;
  // An earlier test registered its (now destroyed) harness context as the
  // singleton; clear it so PresentExitingWidgets reaches this harness's.
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
      h.context_entity());

  auto build_scene = [&](bool with_panel) {
    auto bg = button(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size(ComponentSize{pixels(300), pixels(100)})
                         .with_absolute_position(0.f, 0.f)
                         .with_label("Background")
                         .with_debug_name("bg_button"));
    EntityID panel_id = -1, btn_id = -1;
    if (with_panel) {
      auto panel = div(h.context(), mk(h.root(), 1),
                       ComponentConfig{}
                           .with_size(ComponentSize{pixels(200), pixels(80)})
                           .with_absolute_position(0.f, 0.f)
                           .with_debug_name("exit_panel")
                           .with(ui_motion::on_exit(
                               {.opacity = 0.f},
                               motion::Timeline{.keys = {{0.f, 0.f},
                                                         {0.3f, 1.f}}})));
      panel_id = panel.ent().id;
      auto btn = button(h.context(), mk(panel.ent(), 0),
                        ComponentConfig{}
                            .with_size(ComponentSize{pixels(100), pixels(40)})
                            .with_label("Resume")
                            .with_debug_name("exit_button"));
      btn_id = btn.ent().id;
    }
    return std::tuple{bg.ent().id, panel_id, btn_id};
  };

  h.begin_frame();
  auto [bg_id, panel_id, btn_id] = build_scene(true);
  h.layout_only();
  const auto btn_rect = h.find("exit_button")->rect();
  const float cx = btn_rect.x + btn_rect.width * 0.5f;
  const float cy = btn_rect.y + btn_rect.height * 0.5f;

  // Control: built normally, the panel's button takes the click and focus.
  press_at(h, cx, cy);
  run_clicks(h);
  CHECK(clicked(btn_id));
  CHECK(!clicked(bg_id));
  h.context().set_focus(btn_id);
  CHECK(can_be_focused(h.context(), ent(btn_id)));
  const auto order_before = h.context().build_tab_order();
  CHECK(std::find(order_before.begin(), order_before.end(), btn_id) !=
        order_before.end());

  // Stop building the panel: it is retained for its exit. (Three frames:
  // the harness's first retire is the build frame's, the second starts the
  // exit, the third presents it.)
  for (int i = 0; i < 3; i++) {
    h.begin_frame();
    build_scene(false);
    advance_tracks(h, 0.1f);
    present_exiting(h);
    h.layout_only();
    imm::retire_unbuilt_ui_elements();
    h.coll.cleanup();
  }
  CHECK(alive(h, panel_id));
  CHECK(ent(panel_id).has<Inert>());

  // Focus walk: the button is out of the tab order and focus was cleared
  // off it even though it held focus when the exit started.
  CHECK(!can_be_focused(h.context(), ent(btn_id)));
  const auto order_during = h.context().build_tab_order();
  CHECK(std::find(order_during.begin(), order_during.end(), btn_id) ==
        order_during.end());
  CHECK(!h.context().has_focus(btn_id));

  // Hits: the press lands on the background button behind the fading panel.
  press_at(h, cx, cy);
  run_clicks(h);
  CHECK(!clicked(btn_id));
  CHECK(clicked(bg_id));

  // Keyboard: even with focus forced back onto it, WidgetPress must not
  // activate a button inside an inert subtree.
  h.context().mouse.left_down = false;
  h.context().mouse.just_pressed = false;
  h.context().set_focus(btn_id);
  h.context().last_action = ui_test::TestInputAction::WidgetPress;
  run_clicks(h);
  CHECK(!clicked(btn_id));
  h.context().last_action = ui_test::TestInputAction::None;

  // Rebuilding mid-exit cancels it and makes the subtree interactive again.
  h.begin_frame();
  build_scene(true);
  h.layout_only();
  CHECK(!ent(panel_id).has<Inert>());
  CHECK(can_be_focused(h.context(), ent(btn_id)));
  press_at(h, cx, cy);
  run_clicks(h);
  CHECK(clicked(btn_id));
  CHECK(!clicked(bg_id));

  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
}

static ComponentConfig exit_only_config(motion::Mode mode, float delay = 0.f) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(120), pixels(40)})
      .with_debug_name("exit_row")
      .with(ui_motion::on_exit({.opacity = 0.f}, std::move(mode), delay));
}

// One call site: mk() identity hashes the source location, so rebuilding
// "the same widget" with a different config must go through this helper.
static EntityID build_row_with(ImmTestHarness &h, ComponentConfig config) {
  return div(h.context(), mk(h.root(), 0), std::move(config)).ent().id;
}

static ComponentConfig plain_row_config() {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(120), pixels(40)})
      .with_debug_name("exit_row");
}

TEST(removing_on_exit_rule_drops_the_stale_exit) {
  ui_motion::register_bridge<UIContext<ui_test::TestInputAction>>();
  ImmTestHarness h;
  const EntityID id = build_row_with(
      h, exit_only_config(motion::Timeline{.keys = {{0.f, 0.f}, {0.3f, 1.f}}}));
  h.layout_only();
  CHECK(ent(id).get<ui_motion::HasMotionState>().has_exit);

  // Rebuild with motion but no on_exit: the stored exit must be dropped.
  h.begin_frame();
  build_row_with(h, plain_row_config().with(ui_motion::on_hover({.opacity = 0.5f})));
  h.layout_only();
  CHECK(!ent(id).get<ui_motion::HasMotionState>().has_exit);
  CHECK(!ui_motion::exit_retention(ent(id)));

  // Rebuild with no motion rules at all: still no stale exit.
  h.begin_frame();
  build_row_with(
      h, exit_only_config(motion::Timeline{.keys = {{0.f, 0.f}, {0.3f, 1.f}}}));
  h.layout_only();
  CHECK(ent(id).get<ui_motion::HasMotionState>().has_exit);
  h.begin_frame();
  build_row_with(h, plain_row_config());
  h.layout_only();
  CHECK(!ent(id).get<ui_motion::HasMotionState>().has_exit);

  // Unbuilt now, it retires by the normal grace path: no exit presence, no
  // fade.
  for (int i = 0; i < 3; i++)
    exit_frame(h);
  CHECK(alive(h, id));
  if (!alive(h, id))
    return;
  CHECK(!ent(id).has<HasExitPresence>());
  CHECK(!ent(id).get<ui_motion::HasMotionState>().exiting);
  CHECK_APPROX(opacity_of(id), 1.f);
}

TEST(removing_on_exit_mid_exit_cancels_it) {
  ui_motion::register_bridge<UIContext<ui_test::TestInputAction>>();
  ImmTestHarness h;
  const EntityID id = build_row_with(
      h, exit_only_config(motion::Timeline{.keys = {{0.f, 0.f}, {0.3f, 1.f}}}));
  h.layout_only();
  exit_frame(h);
  exit_frame(h);
  CHECK(alive(h, id));
  if (!alive(h, id))
    return;
  CHECK(ent(id).get<ui_motion::HasMotionState>().exiting);
  CHECK(ent(id).has<Inert>());

  h.begin_frame();
  build_row_with(h, plain_row_config());
  h.layout_only();
  imm::retire_unbuilt_ui_elements();
  h.coll.cleanup();
  CHECK(alive(h, id));
  if (!alive(h, id))
    return;
  CHECK(!ent(id).get<ui_motion::HasMotionState>().has_exit);
  CHECK(!ent(id).get<ui_motion::HasMotionState>().exiting);
  CHECK(!ent(id).has<HasExitPresence>());
  CHECK(!ent(id).has<Inert>());
}

TEST(spring_exit_runs_to_completion) {
  ui_motion::register_bridge<UIContext<ui_test::TestInputAction>>();
  ImmTestHarness h;
  auto built = div(h.context(), mk(h.root(), 0),
                   exit_only_config(motion::Spring::smooth()));
  const EntityID id = built.ent().id;
  h.layout_only();

  bool saw_mid_exit = false;
  for (int i = 0; i < 200 && alive(h, id); i++) {
    h.begin_frame();
    advance_tracks(h, 0.05f);
    present_exiting(h);
    h.layout_only();
    imm::retire_unbuilt_ui_elements();
    h.coll.cleanup();
    if (!alive(h, id))
      break;
    if (ent(id).get<ui_motion::HasMotionState>().exiting)
      CHECK(ent(id).has<Inert>());
    const float opacity = opacity_of(id);
    if (opacity > 0.05f && opacity < 0.95f)
      saw_mid_exit = true;
  }
  CHECK(saw_mid_exit);
  CHECK(!alive(h, id));
}

TEST(delayed_exit_waits_then_completes) {
  ui_motion::register_bridge<UIContext<ui_test::TestInputAction>>();
  ImmTestHarness h;
  auto built = div(h.context(), mk(h.root(), 0),
                   exit_only_config(
                       motion::Timeline{.keys = {{0.f, 0.f}, {0.3f, 1.f}}},
                       0.5f));
  const EntityID id = built.ent().id;
  h.layout_only();

  // Inside the 0.5s delay the widget is retained at full opacity.
  for (int i = 0; i < 3; i++)
    exit_frame(h);
  CHECK(alive(h, id));
  CHECK(ent(id).has<Inert>());
  CHECK(opacity_of(id) > 0.95f);

  bool saw_mid_exit = false;
  for (int i = 0; i < 20 && alive(h, id); i++) {
    exit_frame(h);
    if (!alive(h, id))
      break;
    const float opacity = opacity_of(id);
    if (opacity > 0.05f && opacity < 0.95f)
      saw_mid_exit = true;
  }
  CHECK(saw_mid_exit);
  CHECK(!alive(h, id));
}

TEST(looping_timeline_exit_finishes_after_one_cycle) {
  ui_motion::register_bridge<UIContext<ui_test::TestInputAction>>();
  ImmTestHarness h;
  auto built = div(h.context(), mk(h.root(), 0),
                   exit_only_config(motion::Timeline{
                       .keys = {{0.f, 0.f}, {0.3f, 1.f}},
                       .repeat = motion::Timeline::Repeat::Loop}));
  const EntityID id = built.ent().id;
  h.layout_only();

  // The stored exit mode is normalized: a looping track never settles, so
  // the exit plays one cycle as Repeat::Once.
  const auto &stored = ent(id).get<ui_motion::HasMotionState>().exit_mode;
  const auto *tl = std::get_if<motion::Timeline>(&stored);
  CHECK(tl != nullptr);
  if (tl)
    CHECK(tl->repeat == motion::Timeline::Repeat::Once);

  bool saw_mid_exit = false;
  for (int i = 0; i < 20 && alive(h, id); i++) {
    exit_frame(h);
    if (!alive(h, id))
      break;
    const float opacity = opacity_of(id);
    if (opacity > 0.05f && opacity < 0.95f)
      saw_mid_exit = true;
  }
  CHECK(saw_mid_exit);
  CHECK(!alive(h, id));
}

int main() { return ui_test::run_registered_tests("exit_animation_test"); }
