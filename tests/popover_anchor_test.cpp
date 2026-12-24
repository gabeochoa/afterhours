// popover_anchor_test.cpp
// The exact re-click sequence the rect spelling gets wrong. Dismissal runs on
// the press, the anchor's click becomes visible on a later build, and a
// caller toggling on that click reopens the panel the press just closed.
// These drive real frames -- mouse set before the build, hit resolution and
// clicks after layout -- because the bug is entirely in that ordering.
#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/color_swatch.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

struct Mouse {
  float x = -10, y = -10;
  bool down = false, pressed = false, released = false, moved = false;
};
Mouse press(float x, float y) { return {x, y, true, true}; }
Mouse held(float x, float y, bool moved = false) {
  return {x, y, true, false, false, moved};
}
Mouse release(float x, float y, bool moved = false) {
  return {x, y, false, false, true, moved};
}

// One app frame: the mouse edges are already sampled when the screen builds,
// and the systems that turn them into clicks run after layout.
template <typename Emit> void frame(ImmTestHarness &h, Emit &&emit, Mouse m) {
  auto &ctx = h.context();
  ctx.mouse.pos = {m.x, m.y};
  ctx.mouse.left_down = m.down;
  ctx.mouse.just_pressed = m.pressed;
  ctx.mouse.just_released = m.released;
  ctx.mouse.press_moved = m.moved;
  ctx.prev_hot_id = ctx.hot_id;
  ctx.hot_id = ctx.ROOT;
  h.begin_frame();
  emit();
  h.layout_only();
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &ctx;
  resolver.resolve();
  HandleClicks<ui_test::TestInputAction> clicks;
  clicks.context = &ctx;
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponent>() && e->has<HasClickListener>())
      clicks.for_each_with(*e, e->get<UIComponent>(),
                           e->get<HasClickListener>(), 0.f);
  if (ctx.mouse.left_down && ctx.is_active(ctx.ROOT))
    ctx.set_active(ctx.FAKE);
  else if (!ctx.mouse.left_down)
    ctx.set_active(ctx.ROOT);
}

} // namespace

TEST(reclicking_the_anchor_closes_and_the_click_does_not_reopen) {
  ImmTestHarness h;
  bool open = false;
  auto emit = [&] {
    auto anchor = button(h.context(), mk(h.root(), 0),
                         ComponentConfig{}
                             .with_size(ComponentSize{pixels(120), pixels(30)})
                             .with_absolute_position(100, 100)
                             .with_label("Colour"));
    if (auto pop = popover(h.context(), mk(h.root(), 1), anchor, open,
                           overlay::Placement::Below,
                           ComponentConfig{}.with_size(
                               ComponentSize{pixels(200), pixels(120)})))
      div(h.context(), mk(pop.ent(), 0),
          ComponentConfig{}.with_size(ComponentSize{pixels(80), pixels(20)}));
  };
  frame(h, emit, {});
  frame(h, emit, press(150, 115));
  CHECK(!open); // the click isn't visible until the next build
  frame(h, emit, held(150, 115));
  CHECK(open);
  frame(h, emit, release(150, 115));
  frame(h, emit, {});
  CHECK(open);
  CHECK(h.find("popover_panel") != nullptr);

  frame(h, emit, press(150, 115)); // dismissal reads this as an outside press
  CHECK(!open);
  frame(h, emit, held(150, 115)); // and here's the click that used to reopen
  CHECK(!open);
  frame(h, emit, release(150, 115));
  CHECK(!open);
  frame(h, emit, {});
  CHECK(!open);

  frame(h, emit, press(150, 115)); // a fresh click still opens it
  frame(h, emit, held(150, 115));
  CHECK(open);
}

TEST(release_mode_closes_too_where_the_private_latch_cleared_too_early) {
  ImmTestHarness h;
  bool open = false;
  auto emit = [&] {
    auto anchor = button(h.context(), mk(h.root(), 0),
                         ComponentConfig{}
                             .with_size(ComponentSize{pixels(120), pixels(30)})
                             .with_absolute_position(100, 100)
                             .with_click_activation(
                                 ClickActivationMode::Release)
                             .with_label("Colour"));
    popover(h.context(), mk(h.root(), 1), anchor.ent(), open,
            overlay::Placement::Below,
            ComponentConfig{}.with_size(ComponentSize{pixels(200), pixels(120)}));
  };
  frame(h, emit, {});
  frame(h, emit, press(150, 115));
  frame(h, emit, release(150, 115));
  frame(h, emit, {});
  CHECK(open);

  frame(h, emit, press(150, 115));
  CHECK(!open);
  frame(h, emit, release(150, 115)); // click fires in this frame's systems
  CHECK(!open);
  frame(h, emit, {}); // so it lands here, a build after the release
  CHECK(!open);

  frame(h, emit, press(150, 115));
  frame(h, emit, release(150, 115));
  frame(h, emit, {});
  CHECK(open);
}

TEST(a_press_that_dragged_off_does_not_swallow_the_next_keyboard_toggle) {
  ImmTestHarness h;
  bool open = false;
  EntityID anchor_id = -100;
  auto emit = [&] {
    auto anchor = button(h.context(), mk(h.root(), 0),
                         ComponentConfig{}
                             .with_size(ComponentSize{pixels(120), pixels(30)})
                             .with_absolute_position(100, 100)
                             .with_click_activation(
                                 ClickActivationMode::Release)
                             .with_label("Colour"));
    anchor_id = anchor.ent().id;
    popover(h.context(), mk(h.root(), 1), anchor, open,
            overlay::Placement::Below,
            ComponentConfig{}.with_size(ComponentSize{pixels(200), pixels(120)}));
  };
  frame(h, emit, {});
  frame(h, emit, press(150, 115));
  frame(h, emit, release(150, 115));
  frame(h, emit, {});
  CHECK(open);

  frame(h, emit, press(150, 115));
  frame(h, emit, held(500, 400, true));
  frame(h, emit, release(500, 400, true)); // no click is coming
  frame(h, emit, {});
  CHECK(!open);

  h.context().set_focus(anchor_id);
  h.context().last_action = ui_test::TestInputAction::WidgetPress;
  frame(h, emit, {});
  frame(h, emit, {});
  CHECK(open);
}

TEST(outside_press_still_dismisses_and_a_disabled_anchor_toggles_nothing) {
  ImmTestHarness h;
  bool open = false, disabled = false;
  auto emit = [&] {
    auto anchor = button(h.context(), mk(h.root(), 0),
                         ComponentConfig{}
                             .with_size(ComponentSize{pixels(120), pixels(30)})
                             .with_absolute_position(100, 100)
                             .with_disabled(disabled)
                             .with_label("Colour"));
    popover(h.context(), mk(h.root(), 1), anchor, open,
            overlay::Placement::Below,
            ComponentConfig{}.with_size(ComponentSize{pixels(200), pixels(120)}));
  };
  frame(h, emit, {});
  frame(h, emit, press(150, 115));
  frame(h, emit, held(150, 115));
  frame(h, emit, release(150, 115));
  CHECK(open);
  frame(h, emit, press(600, 400));
  CHECK(!open);
  frame(h, emit, release(600, 400));

  disabled = true;
  frame(h, emit, press(150, 115));
  frame(h, emit, held(150, 115));
  frame(h, emit, release(150, 115));
  frame(h, emit, {});
  CHECK(!open);
}

TEST(the_dropdown_trigger_and_the_swatch_close_their_own_panels) {
  {
    ImmTestHarness h;
    bool open = false;
    std::vector<MenuItem> items{MenuItem{"Open", "", false, false}, MenuItem{"Save", "", false, false}};
    auto emit = [&] {
      dropdown_menu(h.context(), mk(h.root(), 0), "File", items, open,
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(180), pixels(28)})
                        .with_absolute_position(60, 40));
    };
    frame(h, emit, {});
    frame(h, emit, press(100, 54));
    frame(h, emit, held(100, 54));
    CHECK(open);
    frame(h, emit, release(100, 54));
    frame(h, emit, {});
    CHECK(open);
    frame(h, emit, press(100, 54));
    frame(h, emit, held(100, 54));
    CHECK(!open);
    frame(h, emit, release(100, 54));
    frame(h, emit, {});
    CHECK(!open);
  }
  {
    ImmTestHarness h;
    bool open = false;
    Color value{60, 101, 156, 255};
    auto emit = [&] {
      color_swatch_presets(
          h.context(), mk(h.root(), 0), value, open, default_color_presets(),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(180), pixels(28)})
              .with_absolute_position(60, 40)
              // Release mode is the case the swatch's private latch got
              // wrong, since it cleared on the release build.
              .with_click_activation(ClickActivationMode::Release));
    };
    frame(h, emit, {});
    frame(h, emit, press(100, 54));
    frame(h, emit, release(100, 54));
    frame(h, emit, {});
    CHECK(open);
    frame(h, emit, press(100, 54));
    frame(h, emit, release(100, 54));
    frame(h, emit, {});
    CHECK(!open);
  }
}

TEST(the_rect_spelling_still_works_and_a_plain_div_anchor_is_refused) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&] {
    popover(h.context(), mk(h.root(), 0), RectangleType{100, 100, 120, 30},
            open, overlay::Placement::Below,
            ComponentConfig{}.with_size(ComponentSize{pixels(200), pixels(120)}));
  };
  frame(h, emit, {});
  auto *panel = h.find("popover_panel");
  CHECK(panel != nullptr);
  if (panel) {
    CHECK_APPROX(panel->rect().x, 100.f);
    CHECK_APPROX(panel->rect().y, 130.f);
  }
  frame(h, emit, press(600, 400));
  CHECK(!open);

  ImmTestHarness h2;
  bool open2 = false;
  auto emit2 = [&] {
    auto anchor = div(h2.context(), mk(h2.root(), 0),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(120), pixels(30)})
                          .with_absolute_position(100, 100));
    popover(h2.context(), mk(h2.root(), 1), anchor, open2);
  };
  frame(h2, emit2, {});
  frame(h2, emit2, press(150, 115));
  frame(h2, emit2, held(150, 115));
  CHECK(!open2); // a div's bool is always true; that must not toggle
}

TEST(placement_uses_the_anchors_screen_rect) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&] {
    auto parent = div(h.context(), mk(h.root(), 0),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(400), pixels(300)})
                          .with_absolute_position(0, 0)
                          .with_translate(50.f, 40.f));
    auto anchor = button(h.context(), mk(parent.ent(), 0),
                         ComponentConfig{}
                             .with_size(ComponentSize{pixels(120), pixels(30)})
                             .with_absolute_position(100, 100)
                             .with_label("Colour"));
    popover(h.context(), mk(h.root(), 1), anchor, open,
            overlay::Placement::Below,
            ComponentConfig{}.with_size(ComponentSize{pixels(200), pixels(120)}));
  };
  frame(h, emit, {});
  frame(h, emit, {});
  auto *panel = h.find("popover_panel");
  CHECK(panel != nullptr);
  if (panel) {
    // rect() alone would say 100/130, ignoring the parent's translate.
    CHECK_APPROX(panel->rect().x, 150.f);
    CHECK_APPROX(panel->rect().y, 170.f);
  }
}

int main() { return ui_test::run_registered_tests("popover anchor"); }
