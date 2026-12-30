#include "ui_test_harness.h"

#include <afterhours/src/plugins/sound_system.h>
#include <afterhours/src/plugins/ui_motion.h>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {

std::string name_of(const Entity &e) {
  return e.has<UIComponentDebug>() ? e.get<UIComponentDebug>().name()
                                    : std::to_string(e.id);
}

std::string describe(const std::string &prefix, Entity &e,
                     const UIEvent &event) {
  std::string out = prefix + std::string(magic_enum::enum_name(event.kind)) +
                    ":" + name_of(e) + (event.inside ? ":in" : ":out");
  if (event.kind == UIEvent::Kind::Focus || event.kind == UIEvent::Kind::Blur)
    out += ":" + std::string(magic_enum::enum_name(event.focus_source));
  if (event.cancelled)
    out += ":cancelled";
  if (event.target != e.id) {
    OptEntity target = UICollectionHolder::getEntityForID(event.target);
    out += ":target=" + (target.has_value() ? name_of(target.asE())
                                             : std::to_string(event.target));
  }
  return out;
}

bool is(const std::vector<std::string> &got,
        std::vector<std::string> want) {
  if (got != want) {
    fprintf(stderr, "        got [");
    for (const auto &s : got)
      fprintf(stderr, "%s ", s.c_str());
    fprintf(stderr, "] wanted [");
    for (const auto &s : want)
      fprintf(stderr, "%s ", s.c_str());
    fprintf(stderr, "]\n");
  }
  return got == want;
}

bool has(const std::vector<std::string> &got, const std::string &want) {
  if (std::find(got.begin(), got.end(), want) == got.end()) {
    fprintf(stderr, "        missing %s in [", want.c_str());
    for (const auto &s : got)
      fprintf(stderr, "%s ", s.c_str());
    fprintf(stderr, "]\n");
    return false;
  }
  return true;
}

// Drives the real input systems in bridge order, with only tabbing's
// focused-id bookkeeping stood in for (it looks its context up as a
// singleton, which a per-test harness cannot register). The stacked setup
// test covers the untouched bridge, tabbing and drag groups included.
struct Scene {
  ImmTestHarness h;
  HandleSelectOnFocus<TestInputAction> select;
  std::vector<std::string> events;
  Entity *a = nullptr;
  Entity *b = nullptr;
  Entity *strip = nullptr;
  int clicks_a = 0;
  int clicks_b = 0;

  explicit Scene(bool build = true, bool log = true) {
    select.context = &h.context();
    if (log) {
      auto record = [this](Entity &e, const UIEvent &event) {
        events.push_back(describe("", e, event));
      };
      h.context().add_lifecycle(on_hover(record), on_unhover(record),
                                on_focus(record), on_blur(record),
                                on_press(record), on_release(record),
                                on_drag_start(record), on_drag(record),
                                on_drag_end(record), on_click(record));
    }
    if (build)
      build_default();
  }

  LifecycleCallback widget_log(std::string prefix = "w:") {
    return [this, prefix](Entity &e, const UIEvent &event) {
      events.push_back(describe(prefix, e, event));
    };
  }

  void layout() {
    h.layout_only();
    for (const auto &e : UICollectionHolder::get().collection.get_entities())
      if (e && e->has<UIComponent>())
        e->get<UIComponent>().was_rendered_to_screen = true;
  }

  void build_default() {
    h.begin_frame();
    auto box = [&](int index, float x, float y, const char *name) -> Entity & {
      return div(h.context(), mk(h.root(), index),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(100), pixels(40)})
                     .with_absolute_position(x, y)
                     .with_debug_name(name))
          .ent();
    };
    a = &box(0, 0.f, 0.f, "a");
    b = &box(1, 200.f, 0.f, "b");
    strip = &box(2, 0.f, 200.f, "strip");
    a->addComponentIfMissing<HasClickListener>(
        [this](Entity &) { clicks_a++; });
    b->addComponentIfMissing<HasClickListener>(
        [this](Entity &) { clicks_b++; });
    strip->addComponentIfMissing<Hoverable>();
    layout();
  }

  std::vector<Entity *> entities() {
    std::vector<Entity *> out;
    for (const auto &e : UICollectionHolder::get().collection.get_entities())
      if (e)
        out.push_back(e.get());
    return out;
  }

  std::vector<std::string>
  frame(float x, float y, bool down = false, bool just_pressed = false,
        bool just_released = false, bool press_moved = false,
        std::function<void(UIContext<TestInputAction> &)> build = {}) {
    events.clear();
    UIContext<TestInputAction> &ctx = h.context();
    ctx.prev_hot_id = ctx.hot_id;
    ctx.prev_active_id = ctx.active_id;
    ctx.hot_id = ctx.ROOT;
    ctx.focus_source = FocusSource::Grab;
    ctx.mouse.pos = input::MousePosition{x, y};
    ctx.mouse.left_down = down;
    ctx.mouse.just_pressed = just_pressed;
    ctx.mouse.just_released = just_released;
    ctx.mouse.press_moved = press_moved;
    ctx.mouse.moved_this_frame = true;
    if (just_pressed)
      ctx.has_interacted = true;
    if (build)
      build(ctx);

    ctx.focused_ids.clear();
    ctx.focus_order.clear();
    for (Entity *e : entities())
      if (e->has_any<HasClickListener, HasDragListener>()) {
        ctx.focused_ids.insert(e->id);
        ctx.focus_order.push_back(e->id);
      }

    ResolveHitTarget<TestInputAction> resolver;
    resolver.context = &ctx;
    resolver.resolve();

    HandleScrollbarDrag<TestInputAction> scrollbar;
    scrollbar.context = &ctx;
    for (Entity *e : entities())
      if (e->has<UIComponent>() && e->has<HasScrollView>())
        scrollbar.for_each_with(*e, e->get<UIComponent>(),
                                e->get<HasScrollView>(), 0.f);

    HandleClicks<TestInputAction> clicks;
    clicks.context = &ctx;
    for (Entity *e : entities())
      if (e->has<UIComponent>() && e->has<HasClickListener>())
        clicks.for_each_with(*e, e->get<UIComponent>(),
                             e->get<HasClickListener>(), 0.f);

    HandleTrayNavigation<TestInputAction> tray;
    tray.context = &ctx;
    for (Entity *e : entities())
      if (e->has<UIComponent>() && e->has<HasTray>())
        tray.for_each_with(*e, e->get<UIComponent>(), e->get<HasTray>(), 0.f);

    HandleDrags<TestInputAction> drags;
    drags.context = &ctx;
    for (Entity *e : entities())
      if (e->has<UIComponent>() && e->has<HasDragListener>())
        drags.for_each_with(*e, e->get<UIComponent>(),
                            e->get<HasDragListener>(), 0.f);

    for (Entity *e : entities())
      if (e->has<UIComponent>() && e->has<SelectOnFocus>() &&
          e->has<HasClickListener>())
        select.for_each_with(*e, e->get<UIComponent>(),
                             e->get<SelectOnFocus>(),
                             e->get<HasClickListener>(), 0.f);

    ComputeVisualFocusId<TestInputAction> visual;
    visual.for_each_with(h.context_entity(), ctx, 0.f);
    EndUIContextManager<TestInputAction> end;
    end.for_each_with(h.context_entity(), ctx, 0.f);
    DispatchUILifecycle<TestInputAction> dispatch;
    dispatch.context = &ctx;
    dispatch.dispatch();
    return events;
  }

  std::pair<float, float> centre(Entity *e) {
    const auto rect = e->get<UIComponent>().rect();
    return {rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f};
  }

  std::vector<std::string>
  over(Entity *e, bool down = false, bool just_pressed = false,
       bool just_released = false, bool press_moved = false,
       std::function<void(UIContext<TestInputAction> &)> build = {}) {
    const auto [x, y] = centre(e);
    return frame(x, y, down, just_pressed, just_released, press_moved, build);
  }
};

} // namespace

TEST(hover_is_an_edge_not_a_level) {
  Scene s;
  CHECK(is(s.frame(600, 500), {}));
  CHECK(is(s.over(s.a), {"Hover:a:in"}));
  CHECK(is(s.over(s.a), {}));
  CHECK(is(s.over(s.b), {"Unhover:a:out", "Hover:b:in"}));
  CHECK(is(s.frame(600, 500), {"Unhover:b:out"}));
  CHECK(is(s.over(s.strip), {"Hover:strip:in"}));
  CHECK(is(s.over(s.b), {"Unhover:strip:out", "Hover:b:in"}));
}

TEST(press_click_release_in_order_and_holding_repeats_nothing) {
  Scene s;
  CHECK(is(s.over(s.a), {"Hover:a:in"}));
  CHECK(is(s.over(s.a, true, true),
           {"Focus:a:in:Pointer", "Press:a:in", "Click:a:in"}));
  CHECK(s.clicks_a == 1);
  for (int i = 0; i < 5; i++)
    CHECK(is(s.over(s.a, true), {}));
  CHECK(is(s.over(s.a, false, false, true), {"Release:a:in"}));
  CHECK(is(s.over(s.a, true, true), {"Press:a:in", "Click:a:in"}));
}

TEST(release_mode_clicks_after_active_is_cleared) {
  Scene s;
  s.h.context().theme.click_activation_mode = ClickActivationMode::Release;
  CHECK(is(s.over(s.a), {"Hover:a:in"}));
  // Focus follows activation, so in release mode it lands on the release.
  CHECK(is(s.over(s.a, true, true), {"Press:a:in"}));
  CHECK(is(s.over(s.a, true), {}));
  CHECK(is(s.over(s.a, false, false, true),
           {"Focus:a:in:Pointer", "Release:a:in", "Click:a:in"}));
  CHECK(s.clicks_a == 1);
  CHECK(s.h.context().active_id == s.h.context().ROOT);
}

TEST(release_outside_in_release_mode_does_not_click) {
  Scene s;
  s.h.context().theme.click_activation_mode = ClickActivationMode::Release;
  (void)s.over(s.a);
  (void)s.over(s.a, true, true);
  // Hot stays locked to the press while the button is down.
  CHECK(is(s.over(s.b, true), {}));
  CHECK(is(s.over(s.b, false, false, true),
           {"Unhover:a:out", "Hover:b:in", "Release:a:out"}));
  CHECK(s.clicks_a == 0);
  CHECK(s.clicks_b == 0);
}

TEST(arriving_and_pressing_in_one_frame) {
  Scene s;
  CHECK(is(s.over(s.b, true, true),
           {"Hover:b:in", "Focus:b:in:Pointer", "Press:b:in", "Click:b:in"}));
}

TEST(keyboard_focus_and_press) {
  Scene s;
  CHECK(is(s.frame(600, 500, false, false, false, false,
                   [&](UIContext<TestInputAction> &ctx) {
                     ctx.set_focus(s.a->id, FocusSource::Explicit);
                   }),
           {"Focus:a:out:Explicit"}));
  CHECK(is(s.frame(600, 500, false, false, false, false,
                   [](UIContext<TestInputAction> &ctx) {
                     ctx.last_action = TestInputAction::WidgetPress;
                   }),
           {"Click:a:out"}));
  CHECK(s.clicks_a == 1);
  CHECK(is(s.frame(600, 500), {}));
  CHECK(is(s.frame(600, 500, false, false, false, false,
                   [&](UIContext<TestInputAction> &ctx) {
                     ctx.set_focus(s.b->id, FocusSource::Explicit);
                   }),
           {"Blur:a:out:Explicit", "Focus:b:out:Explicit"}));
}

TEST(disabled_gets_no_pointer_events_but_can_take_focus) {
  Scene s;
  CHECK(is(s.over(s.a), {"Hover:a:in"}));
  CHECK(is(s.over(s.a, false, false, false, false,
                  [&](UIContext<TestInputAction> &) {
                    s.a->addComponentIfMissing<IsDisabled>();
                  }),
           {"Unhover:a:out"}));
  CHECK(is(s.over(s.a, true, true), {}));
  CHECK(s.clicks_a == 0);
  CHECK(is(s.over(s.a, false, false, true), {}));
  CHECK(is(s.over(s.a, false, false, false, false,
                  [&](UIContext<TestInputAction> &) {
                    s.a->removeComponentIfExists<IsDisabled>();
                  }),
           {"Hover:a:in"}));
  s.b->addComponentIfMissing<IsDisabled>();
  CHECK(is(s.frame(600, 500, false, false, false, false,
                   [&](UIContext<TestInputAction> &ctx) {
                     ctx.set_focus(s.b->id, FocusSource::Explicit);
                   }),
           {"Unhover:a:out", "Focus:b:out:Explicit"}));
}

TEST(overlapping_widgets_hover_only_the_topmost) {
  Scene s(false);
  s.h.begin_frame();
  auto under = div(s.h.context(), mk(s.h.root(), 0),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(100), pixels(40)})
                       .with_absolute_position(0.f, 0.f)
                       .with_debug_name("under"));
  under.ent().addComponentIfMissing<HasClickListener>([](Entity &) {});
  auto over = div(s.h.context(), mk(s.h.root(), 1),
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(100), pixels(40)})
                      .with_absolute_position(0.f, 0.f)
                      .with_render_layer(5)
                      .with_debug_name("over"));
  over.ent().addComponentIfMissing<HasClickListener>([](Entity &) {});
  s.layout();
  CHECK(is(s.over(&under.ent()), {"Hover:over:in"}));
}

TEST(widget_handlers_hear_descendants_without_parent_churn) {
  Scene s(false);
  s.h.begin_frame();
  auto row = div(s.h.context(), mk(s.h.root(), 0),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(300), pixels(80)})
                     .with_absolute_position(0.f, 0.f)
                     .with_flex_direction(FlexDirection::Row)
                     .with_debug_name("row")
                     .with(on_hover(s.widget_log()))
                     .with(on_unhover(s.widget_log()))
                     .with(on_click(s.widget_log())));
  auto a = button(s.h.context(), mk(row.ent(), 0),
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(100), pixels(40)})
                      .with_label("A")
                      .with_debug_name("a"));
  auto b = button(s.h.context(), mk(row.ent(), 1),
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(100), pixels(40)})
                      .with_label("B")
                      .with_debug_name("b"));
  s.layout();

  CHECK(is(s.over(&a.ent()), {"w:Hover:row:in:target=a", "Hover:a:in"}));
  CHECK(is(s.over(&b.ent()), {"Unhover:a:out", "Hover:b:in"}));
  CHECK(is(s.over(&b.ent(), true, true),
           {"Focus:b:in:Pointer", "Press:b:in", "w:Click:row:in:target=b",
            "Click:b:in"}));
  CHECK(is(s.over(&b.ent(), false, false, true), {"Release:b:in"}));
  CHECK(is(s.frame(600, 500),
           {"w:Unhover:row:out:target=b", "Unhover:b:out"}));
}

TEST(plain_div_hover_press_and_config_replacement) {
  Scene s(false);
  Entity *plain = nullptr;
  auto rebuild = [&](ComponentConfig config) {
    s.h.begin_frame();
    plain = &div(s.h.context(), mk(s.h.root(), 0),
                 config.with_size(ComponentSize{pixels(100), pixels(40)})
                     .with_absolute_position(0.f, 0.f)
                     .with_debug_name("plain"))
                 .ent();
    s.layout();
  };

  rebuild(ComponentConfig{}
              .with(on_hover(s.widget_log("v1:")))
              .with(on_press(s.widget_log("v1:")))
              .with(on_release(s.widget_log("v1:"))));
  CHECK(is(s.over(plain), {"v1:Hover:plain:in", "Hover:plain:in"}));
  // Hit-testable, so it can be pressed; no click listener, so no click.
  CHECK(is(s.over(plain, true, true), {"v1:Press:plain:in", "Press:plain:in"}));
  CHECK(is(s.over(plain, false, false, true),
           {"v1:Release:plain:in", "Release:plain:in"}));

  rebuild(ComponentConfig{});
  CHECK(is(s.frame(600, 500), {"Unhover:plain:out"}));
  CHECK(is(s.over(plain), {}));

  rebuild(ComponentConfig{}.with(on_hover(s.widget_log("v2:"))));
  CHECK(is(s.over(plain), {"v2:Hover:plain:in", "Hover:plain:in"}));
}

TEST(slider_outer_config_hears_its_track_drag) {
  Scene s(false);
  float value = 0.5f;
  s.h.begin_frame();
  auto volume = slider(s.h.context(), mk(s.h.root(), 0), value,
                       ComponentConfig{}
                           .with_size(ComponentSize{pixels(200), pixels(40)})
                           .with_absolute_position(0.f, 0.f)
                           .with_debug_name("volume")
                           .with(on_drag_start(s.widget_log()))
                           .with(on_drag(s.widget_log()))
                           .with(on_drag_end(s.widget_log())));
  s.layout();
  const auto [x, y] = s.centre(&volume.ent());

  const auto pressed = s.frame(x, y, true, true);
  CHECK(has(pressed, "w:DragStart:volume:in:target=slider_background"));
  CHECK(has(pressed, "w:Drag:volume:in:target=slider_background"));
  CHECK(has(pressed, "DragStart:slider_background:in"));
  CHECK(is(s.frame(x + 40.f, y, true),
           {"w:Drag:volume:in:target=slider_background",
            "Drag:slider_background:in"}));
  CHECK(is(s.frame(x + 40.f, y, false, false, true),
           {"Release:slider_background:in",
            "w:DragEnd:volume:in:target=slider_background",
            "DragEnd:slider_background:in"}));
}

TEST(draggable_parent_claiming_a_press_cancels_the_child) {
  Scene s(false);
  int drags = 0;
  s.h.begin_frame();
  auto parent = div(s.h.context(), mk(s.h.root(), 0),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(300), pixels(100)})
                        .with_absolute_position(0.f, 0.f)
                        .with_debug_name("parent"));
  parent.ent().addComponentIfMissing<HasDragListener>(
      [&](Entity &) { drags++; });
  auto btn = button(s.h.context(), mk(parent.ent(), 0),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(80), pixels(30)})
                        .with_label("B")
                        .with_debug_name("btn"));
  s.layout();

  CHECK(is(s.over(&btn.ent(), true, true), {"Hover:btn:in", "Press:btn:in"}));
  CHECK(is(s.frame(90.f, 15.f, true, false, false, true),
           {"Unhover:btn:out", "Hover:parent:in", "Focus:parent:in:Pointer",
            "Release:btn:out:cancelled", "Press:parent:in",
            "DragStart:parent:in", "Drag:parent:in"}));
  CHECK(drags >= 1);
  CHECK(is(s.frame(90.f, 15.f, false, false, true),
           {"Release:parent:in", "DragEnd:parent:in"}));
}

TEST(tray_reports_its_child_not_its_scaffold) {
  Scene s(false);
  s.h.begin_frame();
  auto opts = tray(s.h.context(), mk(s.h.root(), 0),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(120), pixels(90)})
                       .with_flex_direction(FlexDirection::Column)
                       .with_debug_name("opts"));
  button(s.h.context(), mk(opts.ent(), 0),
         ComponentConfig{}
             .with_size(ComponentSize{pixels(100), pixels(30)})
             .with_label("A")
             .with_debug_name("a"));
  button(s.h.context(), mk(opts.ent(), 1),
         ComponentConfig{}
             .with_size(ComponentSize{pixels(100), pixels(30)})
             .with_label("B")
             .with_debug_name("b"));
  s.layout();

  CHECK(is(s.frame(600, 500, false, false, false, false,
                   [&](UIContext<TestInputAction> &ctx) {
                     ctx.set_focus(opts.ent().id, FocusSource::Explicit);
                     ctx.last_action = TestInputAction::WidgetPress;
                   }),
           {"Focus:opts:out:Explicit", "Click:a:out"}));
}

TEST(select_on_focus_is_a_click) {
  Scene s;
  s.a->addComponentIfMissing<SelectOnFocus>();
  CHECK(is(s.frame(600, 500, false, false, false, false,
                   [&](UIContext<TestInputAction> &ctx) {
                     ctx.set_focus(s.a->id, FocusSource::Explicit);
                   }),
           {"Focus:a:out:Explicit", "Click:a:out"}));
  CHECK(s.clicks_a == 1);
}

TEST(scrollbar_thumb_is_a_drag) {
  Scene s(false);
  s.h.begin_frame();
  auto view = div(s.h.context(), mk(s.h.root(), 0),
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(200), pixels(100)})
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_debug_name("view"));
  s.layout();
  auto &cmp = view.ent().get<UIComponent>();
  auto &scroll = view.ent().get<HasScrollView>();
  scroll.content_size = {200, 500};
  scroll.viewport_size = {200, 100};
  const auto metrics = scrollbar_metrics(scroll, cmp.resolved_scaling_mode,
                                         s.h.context().screen_height);
  const auto geometry = scrollbar_geometry(scroll, cmp.rect(), true,
                                           metrics.thickness, metrics.min_thumb);
  const float x = geometry.thumb.x + geometry.thumb.width / 2.f;
  const float y = geometry.thumb.y + geometry.thumb.height / 2.f;

  CHECK(is(s.frame(x, y, true, true), {"DragStart:view:out", "Drag:view:out"}));
  CHECK(scroll.dragging_scrollbar);
  CHECK(is(s.frame(x, y + 30.f, true), {"Drag:view:out"}));
  CHECK(is(s.frame(x, y + 30.f, false, false, true), {"DragEnd:view:out"}));
}

TEST(menu_sounds_are_a_callback_and_reach_playback) {
  Scene s;
  s.h.context().lifecycle_handlers.clear();
  Entity &emitter = EntityHelper::createEntity();
  auto play = [&](const char *name) {
    auto &req =
        emitter.addComponentIfMissing<sound_system::PlaySoundRequest>(name);
    req.name = name;
  };
  s.h.context().add_lifecycle(
      on_hover([&](Entity &e, const UIEvent &) {
        if (e.has<HasClickListener>())
          play("tick");
      }),
      on_click([&](Entity &, const UIEvent &) { play("click"); }));

  std::vector<float> samples(64, 0.1f);
  sound_system::SoundLibrary::get().add_samples("tick", samples, 44100);
  sound_system::SoundLibrary::get().add_samples("click", samples, 44100);
  sound_system::set_recording(true);
  sound_system::clear_play_log();
  sound_system::SoundPlaybackSystem playback;
  auto drain = [&] {
    if (emitter.has<sound_system::PlaySoundRequest>())
      playback.for_each_with(emitter,
                             emitter.get<sound_system::PlaySoundRequest>(),
                             0.f);
  };

  (void)s.over(s.a);
  CHECK(emitter.has<sound_system::PlaySoundRequest>());
  CHECK(emitter.get<sound_system::PlaySoundRequest>().name == "tick");
  drain();
  (void)s.over(s.a, true, true);
  CHECK(emitter.get<sound_system::PlaySoundRequest>().name == "click");
  drain();
  // A hoverable strip is not a control, and the callback says so.
  (void)s.over(s.a, false, false, true);
  (void)s.over(s.strip);
  CHECK(!emitter.has<sound_system::PlaySoundRequest>());
  CHECK(sound_system::play_log().size() == 2);
  if (sound_system::play_log().size() == 2) {
    CHECK(sound_system::play_log()[0].name == "tick");
    CHECK(sound_system::play_log()[1].name == "click");
  }
}

TEST(destroyed_widget_gets_no_exit_and_a_replacement_still_enters) {
  Scene s;
  CHECK(is(s.over(s.a), {"Hover:a:in"}));
  s.a->cleanup = true;
  s.h.coll.cleanup();
  s.h.begin_frame();
  auto c = div(s.h.context(), mk(s.h.root(), 9),
               ComponentConfig{}
                   .with_size(ComponentSize{pixels(100), pixels(40)})
                   .with_absolute_position(0.f, 0.f)
                   .with_debug_name("c"));
  c.ent().addComponentIfMissing<HasClickListener>([](Entity &) {});
  s.layout();
  CHECK(is(s.over(&c.ent()), {"Hover:c:in"}));
}

TEST(pointer_ownership_cancels_a_press) {
  Scene s;
  (void)s.over(s.a);
  (void)s.over(s.a, true, true);
  CHECK(is(s.over(s.a, true, false, false, false,
                  [](UIContext<TestInputAction> &ctx) {
                    ctx.claim_pointer_ownership();
                  }),
           {"Unhover:a:out", "Release:a:out:cancelled"}));
  CHECK(is(s.over(s.a, false, false, false, false,
                  [](UIContext<TestInputAction> &ctx) {
                    ctx.release_pointer_ownership();
                  }),
           {"Hover:a:in"}));
}

TEST(a_callbacks_focus_move_is_seen_next_frame_with_its_source) {
  Scene s;
  s.h.context().add_lifecycle(on_click([&](Entity &, const UIEvent &) {
    s.h.context().set_focus(s.b->id, FocusSource::Explicit);
  }));
  (void)s.over(s.a);
  CHECK(is(s.over(s.a, true, true),
           {"Focus:a:in:Pointer", "Press:a:in", "Click:a:in"}));
  CHECK(is(s.over(s.a, true),
           {"Blur:a:in:Explicit", "Focus:b:out:Explicit"}));
}

TEST(no_handlers_no_work) {
  Scene s(false, false);
  s.h.begin_frame();
  auto b = button(s.h.context(), mk(s.h.root(), 0),
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(100), pixels(40)})
                      .with_label("B"));
  s.layout();
  CHECK(is(s.over(&b.ent(), true, true), {}));
  CHECK(!s.h.context().lifecycle_in_use);
  CHECK(s.h.context().lifecycle_state.hover.entities.empty());
}

TEST(lifecycle_and_motion_on_hover_coexist) {
  using namespace ui_motion;
  const auto motion = on_hover(MotionProps{.scale = 1.05f});
  const auto lifecycle = on_hover([](Entity &, const UIEvent &) {});
  CHECK(motion.rule.trigger == MotionTrigger::Hover);
  CHECK(lifecycle.kind == UIEvent::Kind::Hover);
}

int main() { return ui_test::run_registered_tests("UI lifecycle tests"); }
