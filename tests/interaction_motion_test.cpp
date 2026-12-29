// interaction_motion_test.cpp
// Press scale, hover crossfade, pressed paint, the travelling focus ring,
// click hysteresis and Theme::lerp. All of it opt-in, so most cases also say
// what an app that asked for none of it still gets.

#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui_motion.h>

#include <limits>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
struct Clean {
  ~Clean() {
    motion::set_reduced(false);
    motion::set_instant(false);
    auto &t = motion::root_entity().addComponentIfMissing<motion::HasTracks>();
    t.floats.clear();
    t.rects.clear();
    t.colors.clear();
    t.vec2s.clear();
    t.timers.clear();
  }
};
void advance_all(ImmTestHarness &h, float dt) {
  for (auto &e : h.coll.get_entities())
    if (e && e->has<motion::HasTracks>())
      e->get<motion::HasTracks>().advance(dt);
  motion::root_entity().addComponentIfMissing<motion::HasTracks>().advance(dt);
}
bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}
void run_clicks(ImmTestHarness &h) {
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &h.context();
  resolver.resolve();
  HandleClicks<ui_test::TestInputAction> sys;
  sys.context = &h.context();
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponent>() && e->has<HasClickListener>())
      sys.for_each_with(*e, e->get<UIComponent>(), e->get<HasClickListener>(),
                        0.f);
}
} // namespace

TEST(press_scale_comes_from_the_widget_or_the_theme) {
  Clean clean;
  ImmTestHarness h;
  auto frame = [&] {
    return button(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(200), pixels(40)})
                      .with_label("Press")
                      .with_press_scale(0.9f));
  };
  auto btn = frame();
  h.layout_only();
  CHECK(!btn.ent().has<HasUIModifiers>() ||
        btn.ent().get<HasUIModifiers>().scale == 1.f);
  h.context().prev_active_id = btn.ent().id;
  h.begin_frame();
  frame();
  advance_all(h, 0.03f);
  h.begin_frame();
  frame();
  const float mid = btn.ent().get<HasUIModifiers>().scale;
  CHECK(mid < 0.995f && mid > 0.9f);
  advance_all(h, 1.f);
  h.begin_frame();
  frame();
  CHECK_APPROX(btn.ent().get<HasUIModifiers>().scale, 0.9f);
  // Release settles back to exactly one.
  h.context().prev_active_id = h.context().ROOT;
  h.begin_frame();
  frame();
  advance_all(h, 1.f);
  h.begin_frame();
  frame();
  CHECK_APPROX(btn.ent().get<HasUIModifiers>().scale, 1.f);
}

TEST(theme_press_scale_spares_plain_divs_and_opt_outs) {
  Clean clean;
  ImmTestHarness h;
  h.context().theme.press_scale = 0.9f;
  auto frame = [&] {
    auto b = button(h.context(), mk(h.root(), 0),
                    ComponentConfig{}.with_size(
                        ComponentSize{pixels(150), pixels(40)}));
    auto d = div(h.context(), mk(h.root(), 1),
                 ComponentConfig{}.with_size(
                     ComponentSize{pixels(150), pixels(40)}));
    auto o = button(h.context(), mk(h.root(), 2),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(150), pixels(40)})
                        .with_press_scale(1.f));
    return std::array{b.ent().id, d.ent().id, o.ent().id};
  };
  auto ids = frame();
  h.layout_only();
  h.begin_frame();
  frame(); // the listener from last frame is what makes it interactive
  auto ent = [&](EntityID id) {
    return UICollectionHolder::getEntityForID(id);
  };
  CHECK(ent(ids[0])->has<motion::HasTracks>());
  CHECK(!ent(ids[1])->has<motion::HasTracks>());
  CHECK(!ent(ids[2])->has<motion::HasTracks>());
}

TEST(hover_crossfades_instead_of_swapping) {
  Clean clean;
  ImmTestHarness h;
  const Color rest{20, 30, 40, 255}, hot{200, 210, 220, 255};
  auto frame = [&] {
    return button(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(200), pixels(40)})
                      .with_custom_background(rest)
                      .with_custom_hover_bg(hot)
                      .with_hover_motion(0.3f));
  };
  auto btn = frame();
  h.layout_only();
  h.context().prev_hot_id = btn.ent().id;
  h.begin_frame();
  frame();
  advance_all(h, 0.05f);
  h.begin_frame();
  frame();
  const Color mid = btn.ent().get<HasColor>().color();
  CHECK(mid.r > rest.r + 5 && mid.r < hot.r - 5);
  CHECK(btn.ent().get<HasColor>().skip_hover_override);
  advance_all(h, 1.f);
  h.begin_frame();
  frame();
  CHECK(same(btn.ent().get<HasColor>().color(), hot));
  h.context().prev_hot_id = h.context().ROOT;
  h.begin_frame();
  frame();
  advance_all(h, 1.f);
  h.begin_frame();
  frame();
  CHECK(same(btn.ent().get<HasColor>().color(), rest));
}

TEST(pressed_paint_needs_active_and_hot) {
  Clean clean;
  ImmTestHarness h;
  const Color rest{20, 30, 40, 255}, hot{80, 90, 100, 255},
      pressed{200, 60, 60, 255};
  auto btn = button(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(200), pixels(40)})
                        .with_custom_background(rest)
                        .with_custom_hover_bg(hot)
                        .with_custom_pressed_bg(pressed));
  h.layout_only();
  auto paint = [&] { return ui::detail::background_for(h.context(), btn.ent()); };
  CHECK(same(paint(), rest));
  h.context().set_hot(btn.ent().id);
  CHECK(same(paint(), hot));
  h.context().set_active(btn.ent().id);
  CHECK(same(paint(), pressed));
  h.context().set_hot(h.context().ROOT); // slid off, still held
  CHECK(same(paint(), rest));
  // overrides carry it, which is what config_size_test exists to force
  ComponentConfig base;
  auto merged = base.apply_overrides(
      ComponentConfig{}.with_custom_pressed_bg(pressed));
  CHECK(merged.pressed_color && same(*merged.pressed_color, pressed));
  // A gradient button presses flat, the way an explicit hover colour does.
  auto grad = button(h.context(), mk(h.root(), 1),
                     ComponentConfig{}
                         .with_size(ComponentSize{pixels(200), pixels(40)})
                         .with_gradient(Color{10, 20, 60, 255},
                                        Color{60, 20, 90, 255})
                         .with_custom_pressed_bg(pressed));
  h.layout_only();
  h.context().set_hot(grad.ent().id);
  h.context().set_active(grad.ent().id);
  auto fill = ui::detail::gradient_fill_for(h.context(), grad.ent(), 1.f);
  CHECK(fill && same(fill->from, pressed) && same(fill->to, pressed));
}

TEST(focus_ring_springs_between_widgets) {
  Clean clean;
  ImmTestHarness h;
  h.context().theme.focus_ring_motion = true;
  auto frame = [&] {
    auto a = button(h.context(), mk(h.root(), 0),
                    ComponentConfig{}.with_size(
                        ComponentSize{pixels(160), pixels(40)}));
    auto b = button(h.context(), mk(h.root(), 1),
                    ComponentConfig{}.with_size(
                        ComponentSize{pixels(260), pixels(40)}));
    return std::pair{a.ent().id, b.ent().id};
  };
  auto [a, b] = frame();
  h.layout_only();
  h.context().visual_focus_id = a;
  h.begin_frame();
  frame();
  h.layout_only();
  auto ent = [&](EntityID id) { return UICollectionHolder::getEntityForID(id); };
  CHECK(!ent(a)->has<HasTravelingFocusRing>()); // first ring snaps

  h.context().visual_focus_id = b;
  h.begin_frame();
  frame();
  h.layout_only();
  CHECK(ent(b)->has<HasTravelingFocusRing>());
  const float start_y = ent(b)->get<HasTravelingFocusRing>().rect.y;
  const float target_y = ent(b)->get<UIComponent>().rect().y;
  CHECK(start_y < target_y - 10.f); // still up at the first widget
  // The renderer believes the travelling rect.
  auto ring = ui::detail::focus_ring_for(h.context(), ent(b).asE(),
                                     ent(b)->get<UIComponent>());
  CHECK(ring.has_value());
  if (ring) CHECK_APPROX(ring->rect.y, start_y);

  advance_all(h, 0.06f);
  h.begin_frame();
  frame();
  h.layout_only();
  const float mid_y = ent(b)->get<HasTravelingFocusRing>().rect.y;
  CHECK(mid_y > start_y + 2.f && mid_y < target_y);
  advance_all(h, 2.f);
  h.begin_frame();
  frame();
  h.layout_only();
  // Settled: the component goes, so clipping and rotation are the old ones.
  CHECK(!ent(b)->has<HasTravelingFocusRing>());

  motion::set_reduced(true);
  h.context().visual_focus_id = a;
  h.begin_frame();
  frame();
  h.layout_only();
  CHECK(!ent(a)->has<HasTravelingFocusRing>());
}

TEST(click_hysteresis_clears_hot_and_gives_the_click_back) {
  Clean clean;
  ImmTestHarness h;
  h.context().theme.click_hysteresis_px = 10.f;
  h.context().theme.click_activation_mode = ClickActivationMode::Release;
  auto btn = button(h.context(), mk(h.root(), 0),
                    ComponentConfig{}.with_size(
                        ComponentSize{pixels(100), pixels(40)}));
  h.layout_only();
  auto &ctx = h.context();
  ctx.mouse.pos = {50.f, 20.f};
  ctx.mouse.left_down = true;
  run_clicks(h);
  CHECK(ctx.is_active(btn.ent().id) && ctx.is_hot(btn.ent().id));

  ctx.mouse.pos = {108.f, 20.f}; // eight pixels past the edge
  ctx.mouse.press_moved = true;
  run_clicks(h);
  CHECK(ctx.is_hot(btn.ent().id));
  ctx.mouse.pos = {300.f, 20.f}; // clearly dragged away
  run_clicks(h);
  CHECK(!ctx.is_hot(btn.ent().id));
  CHECK(ctx.is_active(btn.ent().id)); // the press is still its own
  CHECK(!btn.ent().get<HasClickListener>().down);

  ctx.mouse.pos = {108.f, 20.f};
  run_clicks(h);
  CHECK(ctx.is_hot(btn.ent().id));
  ctx.mouse.left_down = false;
  ctx.mouse.just_released = true;
  run_clicks(h);
  CHECK(btn.ent().get<HasClickListener>().down);

  // Unset is the old lock, however far the cursor goes.
  ImmTestHarness old;
  auto b2 = button(old.context(), mk(old.root(), 0),
                   ComponentConfig{}.with_size(
                       ComponentSize{pixels(100), pixels(40)}));
  old.layout_only();
  old.context().mouse.pos = {50.f, 20.f};
  old.context().mouse.left_down = true;
  run_clicks(old);
  old.context().mouse.pos = {700.f, 500.f};
  run_clicks(old);
  CHECK(old.context().is_hot(b2.ent().id));
}

TEST(theme_lerp_travels_colours_and_switches_the_rest) {
  Theme a, b;
  a.background = {0, 0, 0, 255};
  b.background = {200, 100, 50, 255};
  a.ui_scale = 1.f;
  b.ui_scale = 2.f;
  a.border.reset();
  b.border = Color{255, 0, 0, 255};
  a.highlight_mode = HighlightMode::Split;
  b.highlight_mode = HighlightMode::FollowsMostRecentInput;
  a.press_scale = 1.f;
  b.press_scale = 0.9f;

  CHECK(same(Theme::lerp(a, b, 0.f).background, a.background));
  CHECK(!Theme::lerp(a, b, 0.f).border.has_value());
  CHECK(same(Theme::lerp(a, b, 1.f).background, b.background));
  CHECK(same(Theme::lerp(a, b, std::numeric_limits<float>::quiet_NaN())
                 .background,
             a.background));
  const Theme mid = Theme::lerp(a, b, 0.5f);
  CHECK(std::abs(int(mid.background.r) - 100) <= 1);
  CHECK_APPROX(mid.ui_scale, 1.5f);
  CHECK(mid.border.has_value()); // effective border, no jump
  CHECK(Theme::lerp(a, b, 0.25f).highlight_mode == HighlightMode::Split);
  CHECK(Theme::lerp(a, b, 0.75f).highlight_mode ==
        HighlightMode::FollowsMostRecentInput);
  CHECK(Theme::lerp(a, b, 0.5f).press_scale < 0.96f);
  CHECK(Theme::lerp(a, b, 2.f).ui_scale == 2.f);
}

int main() {
  return ui_test::run_registered_tests("interaction motion");
}
