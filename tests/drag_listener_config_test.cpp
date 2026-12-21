// Hanabi #287: HasDragListener reachable from ComponentConfig, with a
// per-widget threshold. The rig runs the real hit resolution, click, drag
// and reorder systems in their registered order, and feeds the mouse the
// way MousePointerState::update does (press anchor on the press, the
// library-wide press_moved latched at 6px and forgotten on release), so a
// 2px rail and a 20px row are told apart from the global threshold.
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {

struct Rig {
  ImmTestHarness h;
  DragGroupState *groups = nullptr;
  bool run_groups = false;

  // Only the reorder system looks its context up as a singleton, and a
  // singleton registration cannot be replaced, so the one test that needs
  // it runs first and says so.
  void register_singletons() {
    EntityHelper::registerSingleton<UIContext<TestInputAction>>(
        h.context_entity());
    Entity &state = EntityHelper::createPermanentEntity();
    groups = &state.addComponent<DragGroupState>();
    EntityHelper::registerSingleton<DragGroupState>(state);
  }

  UIContext<TestInputAction> &ctx() { return h.context(); }

  template <typename Build>
  void frame(Build &&build, float x, float y, bool down) {
    h.begin_frame();
    ctx().set_hot(ctx().ROOT); // BeginUIContextManager
    build();
    h.layout_only();
    auto &m = ctx().mouse;
    const bool was_down = m.left_down;
    m.pos = {x, y};
    m.left_down = down;
    m.just_pressed = !was_down && down;
    m.just_released = was_down && !down;
    if (m.just_pressed) {
      m.press_pos = m.pos;
      m.press_moved = false;
    } else if (!down) {
      m.press_moved = false;
    } else if (!m.press_moved) {
      m.press_moved =
          m.moved_past_press(MousePointerState::press_drag_threshold_px);
    }

    ResolveHitTarget<TestInputAction> resolve;
    resolve.context = &ctx();
    resolve.resolve();
    HandleClicks<TestInputAction> clicks;
    clicks.context = &ctx();
    HandleDrags<TestInputAction> drags;
    drags.context = &ctx();
    for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
      if (!e || !e->has<UIComponent>())
        continue;
      if (e->has<HasClickListener>())
        clicks.for_each_with(*e, e->get<UIComponent>(),
                             e->get<HasClickListener>(), 0.f);
    }
    for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
      if (!e || !e->has<UIComponent>())
        continue;
      if (e->has<HasDragListener>())
        drags.for_each_with(*e, e->get<UIComponent>(),
                            e->get<HasDragListener>(), 0.f);
    }
    if (run_groups) {
      HandleDragGroupsPostLayout<TestInputAction> sys;
      sys.once(0.f);
    }
    if (!down)
      ctx().set_active(ctx().ROOT); // EndUIContextManager
  }
};

ComponentConfig rail_config(float threshold) {
  return ComponentConfig{}
      .with_size({pixels(24), pixels(300)})
      .with_absolute_position(100, 0)
      .with_drag_threshold(threshold)
      .with_cursor(CursorType::ResizeV)
      .with_debug_name("rail");
}

} // namespace

TEST(drag_listener_wins_over_reorder_and_plain_rows_still_reorder) {
  Rig r;
  r.register_singletons();
  r.run_groups = true;
  {
    int drags = 0;
    const auto build = [&] {
      auto group = div(r.ctx(), mk(r.h.root(), 0),
                       ComponentConfig{}
                           .with_size({pixels(200), pixels(200)})
                           .with_absolute_position(0, 0)
                           .with_flex_direction(FlexDirection::Column)
                           .with_draggable_children());
      for (int i = 0; i < 4; ++i) {
        ComponentConfig row =
            ComponentConfig{}.with_size({pixels(200), pixels(50)});
        if (i == 0) {
          row.with_drag_threshold(2.f);
          row.with_drag_listener([&](Entity &) { ++drags; });
        }
        div(r.ctx(), mk(group.ent(), i), row);
      }
    };
    r.frame(build, 100, 25, true);
    r.frame(build, 100, 140, true);
    CHECK(drags >= 1);
    CHECK(!r.groups->armed);
    CHECK(!r.groups->dragging);
    r.frame(build, 100, 140, false);
    CHECK(r.groups->events.empty());
  }
  {
    // Plain rows in a group, as before.
    const auto build = [&] {
      auto group = div(r.ctx(), mk(r.h.root(), 0),
                       ComponentConfig{}
                           .with_size({pixels(200), pixels(200)})
                           .with_absolute_position(0, 0)
                           .with_flex_direction(FlexDirection::Column)
                           .with_draggable_children());
      for (int i = 0; i < 4; ++i)
        div(r.ctx(), mk(group.ent(), i),
            ComponentConfig{}.with_size({pixels(200), pixels(50)}));
    };
    r.frame(build, 100, 25, true);
    CHECK(r.groups->armed);
    r.frame(build, 100, 140, true);
    CHECK(r.groups->dragging);
  }
}

TEST(plain_div_scrubs_with_no_dead_zone_and_holds_hot_and_focus) {
  Rig r;
  EntityID rail = -1;
  int callbacks = 0;
  bool down_at_build = false, dragging_at_build = false;
  float release_y = -1.f;
  const auto build = [&] {
    ComponentConfig cfg = rail_config(2.f);
    cfg.with_drag_listener([&](Entity &) {
      ++callbacks;
      if (r.ctx().mouse.just_released)
        release_y = r.ctx().mouse.pos.y;
    });
    auto el = div(r.ctx(), mk(r.h.root(), 0), cfg);
    rail = el.id();
    down_at_build = el.drag_down();
    dragging_at_build = el.dragging();
  };

  r.frame(build, 112, 50, true);
  CHECK(callbacks == 1); // the press itself, no threshold first
  CHECK(r.ctx().is_active(rail));
  CHECK(r.ctx().has_focus(rail));

  r.frame(build, 112, 51, true); // 1px: held, not a drag yet
  CHECK(down_at_build);
  CHECK(!dragging_at_build);

  r.frame(build, 112, 54, true); // 4px, under the global 6
  CHECK(!r.ctx().mouse.press_moved);
  r.frame(build, 500, 500, true); // swept well off the rail
  CHECK(down_at_build);
  CHECK(dragging_at_build);
  CHECK(r.ctx().is_hot(rail)); // so the resize cursor holds all sweep
  CHECK(r.ctx().is_active(rail));

  r.frame(build, 112, 50, true); // back to the anchor: still a drag
  CHECK(dragging_at_build);
  r.frame(build, 112, 50, true);
  CHECK(dragging_at_build);

  const int before_release = callbacks;
  r.frame(build, 112, 90, false);
  CHECK(callbacks == before_release + 1); // final position lands
  CHECK(release_y == 90.f);
  r.frame(build, 112, 90, false);
  CHECK(!down_at_build); // and the next build is not held
  CHECK(!dragging_at_build);
}

TEST(child_button_tap_and_small_threshold_claim) {
  Rig r;
  int clicks = 0, drags = 0;
  EntityID rail = -1, mark = -1;
  const auto build = [&] {
    ComponentConfig cfg = ComponentConfig{}
                              .with_size({pixels(200), pixels(100)})
                              .with_absolute_position(0, 0)
                              .with_drag_threshold(2.f);
    cfg.with_drag_listener([&](Entity &) { ++drags; });
    auto parent = div(r.ctx(), mk(r.h.root(), 0), cfg);
    rail = parent.id();
    auto b = button(r.ctx(), mk(parent.ent(), 0),
                    ComponentConfig{}
                        .with_size({pixels(80), pixels(30)})
                        .with_label("mark"));
    mark = b.id();
    b.ent().get<HasClickListener>().cb = [&](Entity &) { ++clicks; };
  };

  r.frame(build, 40, 15, true);
  CHECK(r.ctx().is_active(mark));
  r.frame(build, 40, 15, false);
  CHECK(clicks == 1); // a tap is the child's
  CHECK(drags == 0);

  r.frame(build, 40, 15, true);
  r.frame(build, 44, 15, true); // 4px: past the rail's 2, under the global 6
  CHECK(r.ctx().is_active(rail));
  CHECK(drags >= 1);
  r.frame(build, 44, 15, false);
  CHECK(clicks == 1); // never a click as well
}

TEST(large_threshold_row_keeps_a_ten_pixel_tap) {
  Rig r;
  int clicks = 0, drags = 0;
  const auto build = [&] {
    ComponentConfig cfg = ComponentConfig{}
                              .with_size({pixels(200), pixels(100)})
                              .with_absolute_position(0, 0)
                              .with_drag_threshold(20.f);
    cfg.with_drag_listener([&](Entity &) { ++drags; });
    auto parent = div(r.ctx(), mk(r.h.root(), 0), cfg);
    auto b = button(r.ctx(), mk(parent.ent(), 0),
                    ComponentConfig{}
                        .with_size({pixels(80), pixels(30)})
                        .with_label("row"));
    b.ent().get<HasClickListener>().cb = [&](Entity &) { ++clicks; };
  };
  r.frame(build, 40, 15, true);
  r.frame(build, 50, 15, true); // past the global 6, inside this row's 20
  CHECK(r.ctx().mouse.press_moved);
  CHECK(drags == 0);
  r.frame(build, 50, 15, false);
  CHECK(clicks == 1);
  CHECK(drags == 0);
}

TEST(fast_flick_that_crosses_and_releases_is_a_drag_not_a_tap) {
  Rig r;
  int clicks = 0, drags = 0;
  const auto build = [&] {
    ComponentConfig cfg = ComponentConfig{}
                              .with_size({pixels(200), pixels(100)})
                              .with_absolute_position(0, 0)
                              .with_drag_threshold(2.f);
    cfg.with_drag_listener([&](Entity &) { ++drags; });
    auto parent = div(r.ctx(), mk(r.h.root(), 0), cfg);
    auto b = button(r.ctx(), mk(parent.ent(), 0),
                    ComponentConfig{}
                        .with_size({pixels(80), pixels(30)})
                        .with_label("mark"));
    b.ent().get<HasClickListener>().cb = [&](Entity &) { ++clicks; };
  };
  r.frame(build, 40, 15, true);
  r.frame(build, 90, 15, false); // crossed and let go between frames
  CHECK(drags == 1);
  CHECK(clicks == 0);
}

TEST(hoverable_child_yields_and_hoverable_overlay_wins) {
  {
    Rig r;
    int drags = 0;
    EntityID rail = -1;
    const auto build = [&] {
      ComponentConfig cfg = ComponentConfig{}
                                .with_size({pixels(200), pixels(100)})
                                .with_absolute_position(0, 0)
                                .with_drag_threshold(2.f);
      cfg.with_drag_listener([&](Entity &) { ++drags; });
      auto parent = div(r.ctx(), mk(r.h.root(), 0), cfg);
      rail = parent.id();
      div(r.ctx(), mk(parent.ent(), 0),
          ComponentConfig{}
              .with_size({pixels(200), pixels(100)})
              .with_hoverable());
    };
    r.frame(build, 40, 15, true);
    CHECK(drags == 0); // the child took the press
    r.frame(build, 60, 15, true);
    CHECK(r.ctx().is_active(rail));
    CHECK(drags >= 1);
  }
  {
    Rig r;
    int drags = 0;
    const auto build = [&] {
      ComponentConfig cfg = ComponentConfig{}
                                .with_size({pixels(200), pixels(100)})
                                .with_absolute_position(0, 0)
                                .with_drag_threshold(2.f);
      cfg.with_drag_listener([&](Entity &) { ++drags; });
      div(r.ctx(), mk(r.h.root(), 0), cfg);
      div(r.ctx(), mk(r.h.root(), 1),
          ComponentConfig{}
              .with_size({pixels(200), pixels(100)})
              .with_absolute_position(0, 0)
              .with_hoverable());
    };
    r.frame(build, 40, 15, true);
    r.frame(build, 90, 15, true);
    CHECK(drags == 0); // painted on top, and not its child
  }
}

TEST(disabled_and_draw_only_are_not_gestures) {
  Rig r;
  int drags = 0;
  bool disabled = true;
  const auto build = [&] {
    ComponentConfig cfg = rail_config(2.f);
    cfg.with_disabled(disabled);
    if (!disabled)
      cfg.with_draw_only();
    cfg.with_drag_listener([&](Entity &) { ++drags; });
    div(r.ctx(), mk(r.h.root(), 0), cfg);
  };
  r.frame(build, 112, 50, true);
  r.frame(build, 112, 90, true);
  r.frame(build, 112, 90, false);
  CHECK(drags == 0);
  disabled = false;
  r.frame(build, 112, 50, true);
  r.frame(build, 112, 90, true);
  CHECK(drags == 0);
}

TEST(config_owns_only_its_own_listener) {
  ImmTestHarness h;
  auto &ctx = h.context();
  int first = 0, second = 0;
  ComponentConfig cfg;
  Entity *ent = nullptr;
  // One call site: mk() hashes its source location, so a second div() on
  // another line is another element, not a rebuild of this one.
  const auto build = [&] {
    h.begin_frame();
    ent = &div(ctx, mk(h.root(), 0), cfg).ent();
  };

  cfg = rail_config(3.f);
  cfg.with_drag_listener([&](Entity &) { ++first; });
  build();
  CHECK(ent->has<HasDragListener>());
  CHECK(ent->get<HasDragListener>().threshold_px == 3.f);
  ent->get<HasDragListener>().cb(*ent);
  CHECK(first == 1);

  // Rebuilt with another callback and threshold: the config is the truth.
  cfg = rail_config(9.f);
  cfg.with_drag_listener([&](Entity &) { ++second; });
  build();
  CHECK(ent->get<HasDragListener>().threshold_px == 9.f);
  ent->get<HasDragListener>().cb(*ent);
  CHECK(first == 1);
  CHECK(second == 1);

  // A config that stops asking takes its listener away.
  cfg = ComponentConfig{}.with_size({pixels(24), pixels(300)});
  build();
  CHECK(!ent->has<HasDragListener>());
  CHECK(!ElementResult{*ent}.drag_down());
  CHECK(!ElementResult{*ent}.dragging());

  // One added by hand is not the config's to remove, and a config that
  // mentions dragging sets its threshold without stealing its callback.
  ent->addComponent<HasDragListener>([&](Entity &) { ++first; });
  build();
  CHECK(ent->has<HasDragListener>());
  cfg = rail_config(4.f);
  cfg.with_drag_listener([&](Entity &) { ++second; });
  build();
  CHECK(ent->get<HasDragListener>().threshold_px == 4.f);
  ent->get<HasDragListener>().cb(*ent);
  CHECK(first == 2);
  CHECK(second == 1);

  // Defaults and overrides carry it, and a nonsense threshold is 0.
  ComponentConfig merged =
      ComponentConfig{}.apply_overrides(rail_config(5.f));
  CHECK(merged.drag_listener);
  CHECK(merged.drag_threshold_px == 5.f);
  CHECK(ComponentConfig{}.with_drag_threshold(-3.f).drag_threshold_px ==
        0.f);
  CHECK(ComponentConfig{}
            .with_drag_threshold(std::numeric_limits<float>::quiet_NaN())
            .drag_threshold_px == 0.f);
}

TEST(button_still_activates_on_press_and_then_drags) {
  Rig r;
  int clicks = 0, drags = 0;
  const auto build = [&] {
    ComponentConfig cfg = ComponentConfig{}
                              .with_size({pixels(120), pixels(40)})
                              .with_absolute_position(0, 0)
                              .with_label("both")
                              .with_drag_threshold(2.f);
    cfg.with_drag_listener([&](Entity &) { ++drags; });
    auto b = button(r.ctx(), mk(r.h.root(), 0), cfg);
    b.ent().get<HasClickListener>().cb = [&](Entity &) { ++clicks; };
  };
  r.frame(build, 40, 20, true);
  CHECK(clicks == 1); // theme default is press; a scrubber is a div
  CHECK(drags == 1);
  r.frame(build, 90, 20, true);
  CHECK(drags >= 2);
}

int main() { return ui_test::run_registered_tests("drag listener config"); }
