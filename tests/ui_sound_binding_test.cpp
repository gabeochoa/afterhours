// ui_sound_binding_test.cpp
// The bridge in src/plugins/ui_sound.h, driven through the real UI pass
// rather than by setting hot_id by hand: ResolveHitTarget picks the widget,
// HandleClicks fires it, EndUIContextManager cleans up after it, and only
// then does EmitUISounds run. That order is the point. A binding that read
// the mouse itself would pass a hand-set test and still miss release-mode
// clicks, because EndUIContextManager has already cleared active_id by the
// time anything after the UI pass looks.
//
// Build (from tests/):  make ui_sound_binding_test

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui_sound.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {

// What the sound system would play this frame, and take it off the entities
// the way SoundPlaybackSystem does.
std::vector<std::string> take_requests() {
  EntityHelper::merge_entity_arrays();
  std::vector<std::string> names;
  for (const auto &e : EntityHelper::get_entities()) {
    if (!e || !e->has<sound_system::PlaySoundRequest>())
      continue;
    names.push_back(e->get<sound_system::PlaySoundRequest>().name);
    e->removeComponent<sound_system::PlaySoundRequest>();
  }
  std::sort(names.begin(), names.end());
  return names;
}

// Two clickable boxes side by side, plus a hoverable strip that isn't
// clickable. Absolute positions, so the test isn't at the mercy of layout.
struct Scene {
  ImmTestHarness h;
  ui_sound::EmitUISounds<TestInputAction> sounds;
  Entity *a = nullptr;
  Entity *b = nullptr;
  Entity *strip = nullptr;
  int clicks_a = 0;
  int clicks_b = 0;

  explicit Scene(ui_sound::Config cfg = {.hover_sound = "tick",
                                         .click_sound = "click"})
      : sounds(cfg) {
    sounds.context = &h.context();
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
    h.layout_only();
    for (const auto &e : UICollectionHolder::get().collection.get_entities())
      if (e && e->has<UIComponent>())
        e->get<UIComponent>().was_rendered_to_screen = true;
    (void)take_requests();
  }
  ~Scene() { (void)take_requests(); }

  // One frame in the order an app runs it. BeginUIContextManager's part is
  // the two lines that matter here: remember hot, then clear it.
  std::vector<std::string> frame(float x, float y, bool down = false,
                                 bool just_pressed = false,
                                 bool just_released = false) {
    UIContext<TestInputAction> &ctx = h.context();
    ctx.prev_hot_id = ctx.hot_id;
    ctx.prev_active_id = ctx.active_id;
    ctx.hot_id = ctx.ROOT;
    ctx.mouse.pos = input::MousePosition{x, y};
    ctx.mouse.left_down = down;
    ctx.mouse.just_pressed = just_pressed;
    ctx.mouse.just_released = just_released;
    ctx.mouse.press_moved = false;
    ctx.focused_ids.insert(a->id);
    ctx.focused_ids.insert(b->id);

    ResolveHitTarget<TestInputAction> resolver;
    resolver.context = &ctx;
    resolver.resolve();

    HandleClicks<TestInputAction> clicks;
    clicks.context = &ctx;
    for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
      if (!e || !e->has<UIComponent>() || !e->has<HasClickListener>())
        continue;
      clicks.for_each_with(*e, e->get<UIComponent>(),
                           e->get<HasClickListener>(), 0.f);
    }

    EndUIContextManager<TestInputAction> end;
    end.for_each_with(h.context_entity(), ctx, 0.f);

    sounds.emit();
    return take_requests();
  }

  std::pair<float, float> centre(Entity *e) {
    const auto rect = e->get<UIComponent>().rect();
    return {rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f};
  }
  std::vector<std::string> over(Entity *e, bool down = false,
                                bool just_pressed = false,
                                bool just_released = false) {
    const auto [x, y] = centre(e);
    return frame(x, y, down, just_pressed, just_released);
  }
};

bool is(const std::vector<std::string> &got, std::vector<std::string> want) {
  std::sort(want.begin(), want.end());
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

} // namespace

TEST(hover_ticks_once_per_widget) {
  Scene s;
  CHECK(is(s.frame(600, 500), {}));      // empty space
  CHECK(is(s.over(s.a), {"tick"}));      // arrive
  CHECK(is(s.over(s.a), {}));            // parked
  CHECK(is(s.over(s.a), {}));
  CHECK(is(s.over(s.b), {"tick"}));      // move across
  CHECK(is(s.over(s.b), {}));
  CHECK(is(s.frame(600, 500), {}));      // leave: no sound for leaving
  CHECK(is(s.over(s.b), {"tick"}));      // come back
}

TEST(click_sounds_once_and_holding_does_not_repeat_it) {
  Scene s;
  CHECK(is(s.over(s.a), {"tick"}));
  CHECK(is(s.over(s.a, true, true), {"click"})); // press
  CHECK(s.clicks_a == 1);
  for (int i = 0; i < 5; i++)
    CHECK(is(s.over(s.a, true), {})); // held
  CHECK(is(s.over(s.a, false, false, true), {})); // release, press mode
  CHECK(s.clicks_a == 1);
  // Pressing again clicks again, and the cursor hasn't moved, so no tick.
  CHECK(is(s.over(s.a, true, true), {"click"}));
}

TEST(release_mode_clicks_survive_the_end_of_the_ui_pass) {
  Scene s;
  s.h.context().theme.click_activation_mode = ClickActivationMode::Release;
  CHECK(is(s.over(s.a), {"tick"}));
  CHECK(is(s.over(s.a, true, true), {}));  // press does nothing yet
  CHECK(is(s.over(s.a, true), {}));        // held
  // EndUIContextManager clears active_id on this frame. The click still
  // sounds because the binding reads the flag HandleClicks set.
  CHECK(is(s.over(s.a, false, false, true), {"click"}));
  CHECK(s.clicks_a == 1);
  CHECK(s.h.context().active_id == s.h.context().ROOT);
}

TEST(arriving_and_pressing_in_one_frame_plays_both) {
  Scene s;
  CHECK(is(s.over(s.b, true, true), {"click", "tick"}));
}

TEST(a_drag_that_leaves_the_widget_does_not_tick_on_the_way) {
  Scene s;
  CHECK(is(s.over(s.a), {"tick"}));
  CHECK(is(s.over(s.a, true, true), {"click"}));
  // Hot is locked to the active widget while the button stays down, so
  // dragging across B is silent.
  CHECK(is(s.over(s.b, true), {}));
  CHECK(is(s.frame(600, 500, true), {}));
  CHECK(is(s.frame(600, 500, false, false, true), {}));
  CHECK(is(s.over(s.b), {"tick"}));
}

TEST(keyboard_press_clicks_and_focus_movement_stays_silent) {
  Scene s;
  UIContext<TestInputAction> &ctx = s.h.context();
  ctx.set_focus(s.a->id, FocusSource::Explicit);
  CHECK(is(s.frame(600, 500), {}));
  ctx.last_action = TestInputAction::WidgetPress;
  CHECK(is(s.frame(600, 500), {"click"}));
  CHECK(s.clicks_a == 1);
  // Held key: HandleClicks consumed the action, so there's nothing to repeat.
  CHECK(is(s.frame(600, 500), {}));
  ctx.set_focus(s.b->id, FocusSource::Explicit);
  CHECK(is(s.frame(600, 500), {}));
}

TEST(disabled_and_unclickable_widgets_are_silent) {
  Scene s;
  // Hoverable but not clickable: a tooltip strip shouldn't tick.
  CHECK(is(s.over(s.strip), {}));
  s.b->addComponentIfMissing<IsDisabled>();
  CHECK(is(s.over(s.b), {}));
  CHECK(is(s.over(s.b, true, true), {}));
  CHECK(s.clicks_b == 0);
  // The enabled neighbour still works.
  CHECK(is(s.over(s.a), {"tick"}));
}

TEST(hover_can_cover_everything_hot) {
  Scene s(ui_sound::Config{.hover_sound = "tick",
                           .click_sound = "click",
                           .hover_requires_click_listener = false});
  CHECK(is(s.over(s.strip), {"tick"}));
  CHECK(is(s.over(s.strip, true, true), {})); // still nothing to click
}

TEST(muted_config_emits_nothing_and_unmuting_does_not_catch_up) {
  Scene s;
  s.sounds.config.enabled = false;
  CHECK(is(s.over(s.a), {}));
  CHECK(is(s.over(s.a, true, true), {}));
  CHECK(s.clicks_a == 1); // the UI carried on regardless
  s.sounds.config.enabled = true;
  // The cursor never left, so there's no arrival to announce.
  CHECK(is(s.over(s.a), {}));
  CHECK(is(s.over(s.b), {"tick"}));
}

TEST(unnamed_sounds_are_silent) {
  Scene s(ui_sound::Config{});
  CHECK(is(s.over(s.a), {}));
  CHECK(is(s.over(s.a, true, true), {}));}

TEST(click_only_config) {
  Scene s(ui_sound::Config{.click_sound = "click"});
  CHECK(is(s.over(s.a), {}));
  CHECK(is(s.over(s.a, true, true), {"click"}));
}

TEST(per_widget_overrides_and_mutes) {
  Scene s;
  auto &own = s.b->addComponent<ui_sound::HasUISounds>();
  own.click_sound = "danger";
  CHECK(is(s.over(s.b), {"tick"})); // hover still inherits
  CHECK(is(s.over(s.b, true, true), {"danger"}));
  own.muted = true;
  CHECK(is(s.over(s.a), {"tick"}));
  CHECK(is(s.over(s.b), {}));
  CHECK(is(s.over(s.b, true, true), {}));
  CHECK(s.clicks_b == 2);
}

TEST(overlapping_widgets_tick_once) {
  Scene s;
  // Park B exactly over A. ResolveHitTarget picks one, so the tick is one.
  s.b->get<UIComponent>().absolute_pos_x = 0.f;
  s.b->get<UIComponent>().absolute_pos_y = 0.f;
  s.h.layout_only();
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponent>())
      e->get<UIComponent>().was_rendered_to_screen = true;
  const auto got = s.over(s.a);
  CHECK(got.size() == 1);
}

TEST(requests_reach_the_real_playback_system) {
  Scene s;
  // A loaded sound, so playback records a play instead of warning.
  std::vector<float> samples(64, 0.1f);
  sound_system::SoundLibrary::get().add_samples("click", samples, 44100);
  sound_system::SoundLibrary::get().add_samples("tick", samples, 44100);
  sound_system::set_recording(true);
  sound_system::clear_play_log();

  // Drive a hover and a press without taking the requests away.
  UIContext<TestInputAction> &ctx = s.h.context();
  (void)ctx;
  const auto [x, y] = s.centre(s.a);
  s.sounds.config.enabled = true;
  // Reuse frame(), but it takes requests; instead emit by hand after it.
  (void)s.frame(x, y);
  s.a->get<HasClickListener>().down = true;
  s.sounds.emit();
  EntityHelper::merge_entity_arrays();

  int requests = 0;
  sound_system::SoundPlaybackSystem playback;
  for (const auto &e : EntityHelper::get_entities()) {
    if (!e || !e->has<sound_system::PlaySoundRequest>())
      continue;
    requests++;
    // In the default collection, which is the only one playback iterates.
    CHECK(!e->has<UIComponent>());
    playback.for_each_with(*e, e->get<sound_system::PlaySoundRequest>(), 0.f);
  }
  CHECK(requests == 1);
  CHECK(sound_system::play_log().size() == 1);
  if (sound_system::play_log().size() == 1)
    CHECK(sound_system::play_log()[0].name == "click");
  CHECK(take_requests().empty()); // playback took the component off
}

TEST(request_entities_are_reused) {
  Scene s;
  for (int i = 0; i < 40; i++) {
    (void)s.over(s.a);
    (void)s.over(s.b);
  }
  // Eighty hovers, each consumed before the next, and no pile of empty
  // entities to show for it.
  CHECK(s.sounds.pooled_requests() <= 2);
}

TEST(the_plugin_installs_after_the_ui_pass) {
  SystemManager systems;
  PluginContext ctx(systems);
  ctx.use(UISoundPlugin<TestInputAction>("tick", "click"));
  static_assert(InstallablePlugin<UISoundPlugin<TestInputAction>>);
  // Ticking an empty world shouldn't need a context singleton to exist.
  systems.tick(EntityHelper::get_entities_for_mod(), 0.016f);
  CHECK(take_requests().empty());
}

int main() { return ui_test::run_registered_tests("UI sound binding tests"); }
