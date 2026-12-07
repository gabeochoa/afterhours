
#include "ui_test_harness.h"

#include <cmath>

#include <afterhours/src/plugins/presentation.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

bool near(float a, float b) { return std::fabs(a - b) < 0.02f; }

// Deterministic 0.4s fade: presence is progress, so 0.2s in is 0.5.
motion::Timeline fade() {
  return motion::Timeline{.keys = {{0.f, 0.f}, {0.4f, 1.f}}};
}

presentation::Config motion_config() {
  return presentation::Config{}.with_motion(fade(), fade());
}

// Real apps get this from the AdvanceTracks system each frame; the harness
// runs no systems, so the test steps the presence track by hand.
void advance(Entity &screen, float dt) {
  screen.get<motion::HasTracks>().advance(dt);
}

float opacity_of(Entity &e) { return e.get<HasOpacity>().value; }

using Phase = presentation::Presentation::Phase;
Phase phase_of(Entity &screen) {
  return screen.get<presentation::Presentation>().phase;
}

Entity *backdrop_entity(ImmTestHarness &h) {
  // Freshly built imm entities sit in the temp array until a merge.
  h.coll.merge_entity_arrays();
  for (const auto &e : h.coll.get_entities()) {
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == "presentation_backdrop")
      return e.get();
  }
  return nullptr;
}

// One built frame: host() plus the screen's Resume button when presenting.
struct Frame {
  bool presenting;
  Entity *screen;
  EntityID action_id;
};

template <typename Emit>
Frame build_frame(ImmTestHarness &h, Emit &&emit) {
  h.begin_frame();
  auto screen = emit();
  EntityID action_id = -1;
  if (screen) {
    auto action = button(h.context(), mk(screen.ent(), 1),
                         ComponentConfig{}.with_label("Resume"));
    action_id = action.ent().id;
  }
  return {static_cast<bool>(screen), &screen.ent(), action_id};
}

} // namespace

TEST(present_gates_input_and_dismiss_restores) {
  ImmTestHarness h;
  auto trigger = button(h.context(), mk(h.root(), 9),
                        ComponentConfig{}.with_label("Open"));
  h.context().set_focus(trigger.ent().id);
  bool open = true;
  auto emit = [&] { return presentation::host(h.context(), mk(h.root(), 0), open); };
  auto screen = emit();
  CHECK(screen);
  auto action = button(h.context(), mk(screen.ent(), 1),
                       ComponentConfig{}.with_label("Resume"));
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  CHECK(h.context().is_input_allowed(action.ent().id));
  CHECK_APPROX(presentation::presence_of(screen.ent()), 1.f);
  h.context().set_focus(action.ent().id);
  h.layout_only();
  open = false;
  h.begin_frame();
  auto gone = emit();
  CHECK(!gone);
  CHECK(h.context().is_input_allowed(trigger.ent().id));
  CHECK(h.context().focus_id == trigger.ent().id);
  CHECK(screen.ent().has<ShouldHide>());
}

TEST(closed_screen_does_not_gate) {
  ImmTestHarness h;
  auto trigger = button(h.context(), mk(h.root(), 9),
                        ComponentConfig{}.with_label("Open"));
  bool open = false;
  auto screen = presentation::host(h.context(), mk(h.root(), 0), open);
  CHECK(!screen);
  CHECK(h.context().is_input_allowed(trigger.ent().id));
}

TEST(enter_fade_steps_presence_and_gates_background) {
  ImmTestHarness h;
  motion::set_instant(false);
  auto trigger = button(h.context(), mk(h.root(), 9),
                        ComponentConfig{}.with_label("Open"));
  h.context().set_focus(trigger.ent().id);
  bool open = true;
  auto emit = [&] {
    return presentation::host(h.context(), mk(h.root(), 0), open,
                              motion_config());
  };

  Frame f = build_frame(h, emit);
  CHECK(f.presenting);
  CHECK(phase_of(*f.screen) == Phase::Entering);
  CHECK(near(presentation::presence_of(*f.screen), 0.f));
  CHECK(near(opacity_of(*f.screen), 0.f));
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  CHECK(h.context().is_input_allowed(f.action_id));

  advance(*f.screen, 0.2f);
  f = build_frame(h, emit);
  CHECK(phase_of(*f.screen) == Phase::Entering);
  CHECK(near(presentation::presence_of(*f.screen), 0.5f));
  CHECK(near(opacity_of(*f.screen), 0.5f));
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  CHECK(h.context().is_input_allowed(f.action_id));

  advance(*f.screen, 0.2f);
  f = build_frame(h, emit);
  CHECK(phase_of(*f.screen) == Phase::Visible);
  CHECK(near(presentation::presence_of(*f.screen), 1.f));
  CHECK(near(opacity_of(*f.screen), 1.f));
}

TEST(exiting_phase_gates_screen_and_background_until_false) {
  ImmTestHarness h;
  motion::set_instant(false);
  auto trigger = button(h.context(), mk(h.root(), 9),
                        ComponentConfig{}.with_label("Open"));
  h.context().set_focus(trigger.ent().id);
  bool open = true;
  auto emit = [&] {
    return presentation::host(h.context(), mk(h.root(), 0), open,
                              motion_config());
  };
  Frame f = build_frame(h, emit);
  advance(*f.screen, 0.4f);
  f = build_frame(h, emit);
  CHECK(phase_of(*f.screen) == Phase::Visible);
  h.context().set_focus(f.action_id);

  open = false;
  f = build_frame(h, emit);
  CHECK(f.presenting);
  CHECK(phase_of(*f.screen) == Phase::Exiting);
  CHECK(near(presentation::presence_of(*f.screen), 1.f));
  CHECK(!f.screen->has<ShouldHide>());
  // Mid-exit nothing takes input: not the background, and not the
  // fading screen's own controls either.
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  CHECK(!h.context().is_input_allowed(f.action_id));
  CHECK(h.context().focus_id == f.action_id);

  advance(*f.screen, 0.2f);
  f = build_frame(h, emit);
  CHECK(f.presenting);
  CHECK(phase_of(*f.screen) == Phase::Exiting);
  CHECK(near(presentation::presence_of(*f.screen), 0.5f));
  CHECK(near(opacity_of(*f.screen), 0.5f));
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  CHECK(!h.context().is_input_allowed(f.action_id));

  advance(*f.screen, 0.2f);
  f = build_frame(h, emit);
  CHECK(!f.presenting);
  CHECK(phase_of(*f.screen) == Phase::Hidden);
  CHECK(f.screen->has<ShouldHide>());
  CHECK(h.context().is_input_allowed(trigger.ent().id));
  CHECK(h.context().focus_id == trigger.ent().id);
}

TEST(reopen_during_exit_reverses_and_keeps_original_focus_capture) {
  ImmTestHarness h;
  motion::set_instant(false);
  auto trigger = button(h.context(), mk(h.root(), 9),
                        ComponentConfig{}.with_label("Open"));
  auto other = button(h.context(), mk(h.root(), 10),
                      ComponentConfig{}.with_label("Other"));
  h.context().set_focus(trigger.ent().id);
  bool open = true;
  auto emit = [&] {
    return presentation::host(h.context(), mk(h.root(), 0), open,
                              motion_config());
  };
  Frame f = build_frame(h, emit);
  advance(*f.screen, 0.4f);
  f = build_frame(h, emit);
  h.context().set_focus(f.action_id);

  open = false;
  f = build_frame(h, emit);
  advance(*f.screen, 0.2f);
  f = build_frame(h, emit);
  CHECK(phase_of(*f.screen) == Phase::Exiting);
  CHECK(near(presentation::presence_of(*f.screen), 0.5f));

  // Focus landing outside mid-exit must not become the new restore
  // target: reopening keeps the capture from the original open.
  h.context().set_focus(other.ent().id);
  open = true;
  f = build_frame(h, emit);
  CHECK(f.presenting);
  CHECK(phase_of(*f.screen) == Phase::Entering);
  CHECK(near(presentation::presence_of(*f.screen), 0.5f));
  CHECK(h.context().is_input_allowed(f.action_id));
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  CHECK(h.context().focus_id == h.context().ROOT);

  advance(*f.screen, 0.2f);
  f = build_frame(h, emit);
  CHECK(near(presentation::presence_of(*f.screen), 0.75f));
  advance(*f.screen, 0.2f);
  f = build_frame(h, emit);
  CHECK(phase_of(*f.screen) == Phase::Visible);
  CHECK(near(presentation::presence_of(*f.screen), 1.f));

  h.context().set_focus(f.action_id);
  open = false;
  f = build_frame(h, emit);
  advance(*f.screen, 0.4f);
  f = build_frame(h, emit);
  CHECK(!f.presenting);
  CHECK(h.context().focus_id == trigger.ent().id);
  CHECK(h.context().is_input_allowed(trigger.ent().id));
}

TEST(dismiss_with_destroyed_trigger_does_not_focus_its_recycled_id) {
  ImmTestHarness h;
  auto make_focusable = [&] {
    Entity &e = h.coll.createEntity();
    e.addComponent<UIComponent>(e.id);
    e.addComponent<HasClickListener>([](Entity &) {});
    return &e;
  };
  Entity *trigger = make_focusable();
  const EntityID dead_id = trigger->id;
  h.begin_frame();
  h.context().set_focus(dead_id);
  bool open = true;
  auto emit = [&] { return presentation::host(h.context(), mk(h.root(), 0), open); };
  auto screen = emit();
  auto action = button(h.context(), mk(screen.ent(), 1),
                       ComponentConfig{}.with_label("Resume"));
  h.context().set_focus(action.ent().id);

  trigger->cleanup = true;
  h.coll.cleanup();
  Entity *recycled = make_focusable();
  CHECK(recycled->id == dead_id);
  h.begin_frame();

  open = false;
  auto gone = emit();
  CHECK(!gone);
  CHECK(h.context().focus_id == h.context().ROOT);
  CHECK(h.context().focus_id != recycled->id);
}

TEST(dismiss_with_hidden_trigger_leaves_focus_clear) {
  ImmTestHarness h;
  auto trigger = button(h.context(), mk(h.root(), 9),
                        ComponentConfig{}.with_label("Open"));
  h.context().set_focus(trigger.ent().id);
  bool open = true;
  auto emit = [&] { return presentation::host(h.context(), mk(h.root(), 0), open); };
  auto screen = emit();
  auto action = button(h.context(), mk(screen.ent(), 1),
                       ComponentConfig{}.with_label("Resume"));
  h.context().set_focus(action.ent().id);
  trigger.ent().addComponent<ShouldHide>();

  open = false;
  h.begin_frame();
  auto gone = emit();
  CHECK(!gone);
  CHECK(h.context().focus_id == h.context().ROOT);
  CHECK(h.context().focus_id != trigger.ent().id);
}

TEST(backdrop_opt_in_dims_gated_background_and_fades_with_presence) {
  ImmTestHarness h;
  motion::set_instant(false);
  auto trigger = button(h.context(), mk(h.root(), 9),
                        ComponentConfig{}.with_label("Open"));
  bool open = true;
  auto config = motion_config().with_backdrop();
  auto emit = [&] {
    return presentation::host(h.context(), mk(h.root(), 0), open, config);
  };
  Frame f = build_frame(h, emit);
  Entity *backdrop = backdrop_entity(h);
  CHECK(backdrop != nullptr);
  CHECK(backdrop && !backdrop->has<ShouldHide>());
  CHECK(backdrop && near(opacity_of(*backdrop), 0.f));
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  CHECK(h.context().is_input_allowed(f.action_id));

  advance(*f.screen, 0.2f);
  f = build_frame(h, emit);
  backdrop = backdrop_entity(h);
  CHECK(backdrop != nullptr);
  CHECK(backdrop && near(opacity_of(*backdrop), 0.5f));
  h.layout_only();
  auto *backdrop_cmp = h.find("presentation_backdrop");
  CHECK(backdrop_cmp != nullptr);
  CHECK_APPROX(backdrop_cmp->rect().x, 0.f);
  CHECK_APPROX(backdrop_cmp->rect().y, 0.f);
  CHECK_APPROX(backdrop_cmp->rect().width, 800.f);
  CHECK_APPROX(backdrop_cmp->rect().height, 600.f);
  // Background below the dim, screen content above it.
  CHECK(backdrop_cmp->render_layer > trigger.cmp().render_layer);
  CHECK(f.screen->get<UIComponent>().render_layer > backdrop_cmp->render_layer);

  advance(*f.screen, 0.2f);
  f = build_frame(h, emit);
  open = false;
  f = build_frame(h, emit);
  advance(*f.screen, 0.2f);
  f = build_frame(h, emit);
  backdrop = backdrop_entity(h);
  CHECK(backdrop != nullptr);
  CHECK(backdrop && !backdrop->has<ShouldHide>());
  CHECK(backdrop && near(opacity_of(*backdrop), 0.5f));

  advance(*f.screen, 0.2f);
  f = build_frame(h, emit);
  CHECK(!f.presenting);
  backdrop = backdrop_entity(h);
  CHECK(backdrop != nullptr);
  CHECK(backdrop && backdrop->has<ShouldHide>());
  CHECK(h.context().is_input_allowed(trigger.ent().id));
}

TEST(no_backdrop_by_default_still_gates_background) {
  ImmTestHarness h;
  auto trigger = button(h.context(), mk(h.root(), 9),
                        ComponentConfig{}.with_label("Open"));
  bool open = true;
  auto screen = presentation::host(h.context(), mk(h.root(), 0), open);
  CHECK(screen);
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  Entity *backdrop = backdrop_entity(h);
  CHECK(backdrop == nullptr || backdrop->has<ShouldHide>());
}

int main() { return ui_test::run_registered_tests("presentation tests"); }
