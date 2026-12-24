#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/tooltip.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {
TooltipState &ensure_state() {
  if (!EntityHelper::has_singleton<TooltipState>()) {
    auto &e = EntityHelper::createPermanentEntity();
    e.addComponent<TooltipState>();
    EntityHelper::registerSingleton<TooltipState>(e);
  }
  auto &s = *EntityHelper::get_singleton_cmp<TooltipState>();
  s.hovered = -1;
  s.showing = -1;
  s.elapsed = 0.f;
  s.text.clear();
  return s;
}
}

TEST(focus_shows_tooltip_immediately_and_dismisses_on_leave) {
  ui_test::ImmTestHarness h;
  auto &state = ensure_state();
  h.begin_frame();
  auto w = div(h.context(), mk(h.root(), 0),
               ComponentConfig{}.with_size({pixels(40), pixels(40)})
                   .with_tooltip("hint", 5.f));
  h.context().hot_id = -1;
  h.context().set_focus(w.ent().id);
  UpdateTooltips<ui_test::TestInputAction> update;
  update.for_each_with(h.context_entity(), h.context(), 0.f);
  CHECK(state.is_showing());
  CHECK(state.text == "hint");
  h.context().set_focus(-1);
  update.for_each_with(h.context_entity(), h.context(), 0.f);
  CHECK(!state.is_showing());
}

TEST(placement_setter_reaches_state_and_flips_at_screen_edge) {
  ui_test::ImmTestHarness h;
  auto &state = ensure_state();
  h.begin_frame();
  auto w = div(h.context(), mk(h.root(), 0),
               ComponentConfig{}.with_size({pixels(40), pixels(40)})
                   .with_tooltip("hint", 0.f)
                   .with_tooltip_placement(overlay::Placement::Right));
  CHECK(w.ent().get<HasTooltip>().placement == overlay::Placement::Right);
  h.context().hot_id = w.ent().id;
  UpdateTooltips<ui_test::TestInputAction> update;
  update.for_each_with(h.context_entity(), h.context(), 0.f);
  update.for_each_with(h.context_entity(), h.context(), 0.f);
  CHECK(state.placement == overlay::Placement::Right);

  if (!EntityHelper::has_singleton<FontManager>()) {
    auto &fe = EntityHelper::createPermanentEntity();
    fe.addComponent<FontManager>().load_font("Interface", get_default_font());
    EntityHelper::registerSingleton<FontManager>(fe);
  } else {
    h.render_font();
  }
  state.showing = w.ent().id;
  state.anchor = {700, 100, 60, 30};
  state.text = "hint";
  state.font_size = std::nullopt;
  state.padding = 8.f;
  state.gap = 4.f;
  set_measure_text_fn([](const char *, float size, float) {
    return Vector2Type{100.f, size};
  });
  clear_draw_calls();
  RenderTooltip<ui_test::TestInputAction> renderer;
  renderer.for_each_with(h.context_entity(), h.context(), 0.f);
  const auto boxes = h.drawn("rectangle_rounded");
  CHECK(boxes.size() == 1);
  if (!boxes.empty()) CHECK(boxes.front().rect.x < 700.f);
}

TEST(rebuild_refreshes_text_placement_anchor_and_clears) {
  ui_test::ImmTestHarness h;
  auto &state = ensure_state();
  auto emit = [&](const std::string &text, overlay::Placement p, float x) {
    h.begin_frame();
    auto w = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}.with_size({pixels(40), pixels(40)})
                     .with_absolute_position(x, 100)
                     .with_tooltip(text, 0.f)
                     .with_tooltip_placement(p));
    h.layout_only();
    return w;
  };
  auto first = emit("first", overlay::Placement::Below, 100);
  const EntityID id = first.ent().id;
  h.context().hot_id = id;
  UpdateTooltips<ui_test::TestInputAction> update;
  update.for_each_with(h.context_entity(), h.context(), 0.f);
  update.for_each_with(h.context_entity(), h.context(), 0.f);
  CHECK(state.text == "first");
  const float old_x = state.anchor.x;

  auto second = emit("second", overlay::Placement::Above, 200);
  CHECK(second.ent().id == id);
  CHECK(second.ent().get<HasTooltip>().text == "second");
  CHECK(second.ent().get<HasTooltip>().placement == overlay::Placement::Above);
  update.for_each_with(h.context_entity(), h.context(), 0.f);
  CHECK(state.text == "second");
  CHECK(state.placement == overlay::Placement::Above);
  CHECK(state.anchor.x != old_x);

  auto cleared = emit("", overlay::Placement::Below, 200);
  CHECK(cleared.ent().id == id);
  CHECK(!cleared.ent().has<HasTooltip>());
  update.for_each_with(h.context_entity(), h.context(), 0.f);
  CHECK(!state.is_showing());
}


namespace {
struct TooltipMotionGuard {
  TooltipState &state;
  explicit TooltipMotionGuard(TooltipState &s) : state(s) {
    tooltip_motion() = TooltipMotion{.enter_seconds = 0.45f, .warm_seconds = 0.5f, .from_scale = 0.8f};
    state.presence = motion::Track<float>{};
    state.warm_left = 0.f;
  }
  ~TooltipMotionGuard() {
    tooltip_motion().reset();
    motion::set_reduced(false);
    state.presence = motion::Track<float>{};
    state.warm_left = 0.f;
  }
};
} // namespace

TEST(cold_tooltip_waits_and_fades_then_the_toolbar_stays_warm) {
  ui_test::ImmTestHarness h;
  auto &state = ensure_state();
  TooltipMotionGuard guard(state);
  h.begin_frame();
  auto a = div(h.context(), mk(h.root(), 0),
               ComponentConfig{}.with_size({pixels(40), pixels(40)})
                   .with_tooltip("first", 0.5f));
  auto b = div(h.context(), mk(h.root(), 1),
               ComponentConfig{}.with_size({pixels(40), pixels(40)})
                   .with_tooltip("second", 0.5f));
  UpdateTooltips<ui_test::TestInputAction> update;
  auto step = [&](float dt) { update.for_each_with(h.context_entity(), h.context(), dt); };

  h.context().hot_id = a.ent().id;
  step(0.f);
  for (int i = 0; i < 4; i++) step(0.1f);
  CHECK(!state.is_showing()); // the delay is still the delay
  step(0.1f);
  CHECK(state.is_showing());
  step(0.1f);
  CHECK(state.presence_value() > 0.f);
  CHECK(state.presence_value() < 1.f);

  // Straight to the neighbour: no second wait, no second fade.
  h.context().hot_id = b.ent().id;
  step(1.f / 60.f);
  CHECK(state.is_showing());
  CHECK(state.text == "second");
  CHECK_APPROX(state.presence_value(), 1.f);

  // A brief gap doesn't cool it down either.
  h.context().hot_id = -1;
  step(0.1f); step(0.1f);
  h.context().hot_id = a.ent().id;
  step(1.f / 60.f);
  CHECK(state.is_showing());
  CHECK_APPROX(state.presence_value(), 1.f);

  // Long enough away and the next one is cold again.
  h.context().hot_id = -1;
  for (int i = 0; i < 8; i++) step(0.1f);
  h.context().hot_id = b.ent().id;
  step(0.f); step(0.1f);
  CHECK(!state.is_showing());
}

TEST(hovering_past_something_that_never_showed_earns_no_warmth) {
  ui_test::ImmTestHarness h;
  auto &state = ensure_state();
  TooltipMotionGuard guard(state);
  h.begin_frame();
  auto a = div(h.context(), mk(h.root(), 0),
               ComponentConfig{}.with_size({pixels(40), pixels(40)})
                   .with_tooltip("first", 0.5f));
  auto b = div(h.context(), mk(h.root(), 1),
               ComponentConfig{}.with_size({pixels(40), pixels(40)})
                   .with_tooltip("second", 0.5f));
  UpdateTooltips<ui_test::TestInputAction> update;
  auto step = [&](float dt) { update.for_each_with(h.context_entity(), h.context(), dt); };
  h.context().hot_id = a.ent().id;
  step(0.f); step(0.1f); step(0.1f);
  h.context().hot_id = b.ent().id;
  step(0.f); step(0.1f);
  CHECK(!state.is_showing());
}

TEST(reduced_motion_tooltips_still_fade_and_stay_warm) {
  ui_test::ImmTestHarness h;
  auto &state = ensure_state();
  TooltipMotionGuard guard(state);
  motion::set_reduced(true);
  h.begin_frame();
  auto a = div(h.context(), mk(h.root(), 0),
               ComponentConfig{}.with_size({pixels(40), pixels(40)})
                   .with_tooltip("calm", 0.f));
  UpdateTooltips<ui_test::TestInputAction> update;
  auto step = [&](float dt) { update.for_each_with(h.context_entity(), h.context(), dt); };
  h.context().hot_id = a.ent().id;
  step(0.f); step(0.01f);
  CHECK(state.is_showing());
  step(0.05f);
  CHECK(state.presence_value() > 0.f);
  CHECK(state.presence_value() < 1.f);
  step(0.1f); step(0.05f); // 150ms cap, not the 450 asked for
  CHECK_APPROX(state.presence_value(), 1.f);
}

int main() { return ui_test::run_registered_tests("tooltip"); }
