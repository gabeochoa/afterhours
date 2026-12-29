// Scroll physics (WMT:648-651, 656, 663): momentum, rubber banding, a
// time constant, the trackpad bypass, glide_to and frame wakes.
//
// Wheel cases go through #714's real router on a real tree, because the
// interesting claims are about what the route does with a delta -- a rubber
// view absorbing an edge its parent would otherwise take, a precise delta
// landing without a second easing. Only the clock cases drive ease_scroll
// alone, and those are about the clock.

#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

constexpr float FRAME = 1.f / 60.f;

struct Views {
  ui_test::ImmTestHarness h;
  Entity *outer = nullptr;
  Entity *inner = nullptr;

  explicit Views(const ComponentConfig &inner_extra = {}) {
    testing::test_input::detail::test_mode = true;
    testing::input_injector::reset_all();
    h.begin_frame();
    auto o = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}
                     .with_size({pixels(300), pixels(300)})
                     .with_absolute_position(0, 0)
                     .with_overflow(Overflow::Scroll, Axis::Y));
    ComponentConfig cfg = inner_extra;
    cfg.with_size({pixels(200), pixels(100)})
        .with_overflow(Overflow::Scroll, Axis::Y);
    auto i = div(h.context(), mk(o.ent(), 0), cfg);
    h.layout_only();
    outer = &o.ent();
    inner = &i.ent();
    outer->get<HasScrollView>().content_size = {300, 1000};
    inner->get<HasScrollView>().content_size = {200, 500}; // 400 of travel
    h.context().mouse.pos = {50, 50};
    wheel(0); // one real frame, so the system has measured the viewports
  }
  ~Views() {
    testing::input_injector::reset_all();
    testing::test_input::detail::test_mode = false;
    input::reset_wheel_routing();
    motion::set_instant(false);
  }
  HasScrollView &in() { return inner->get<HasScrollView>(); }
  HasScrollView &out() { return outer->get<HasScrollView>(); }

  void wheel(float dy, WheelDeltaKind kind = WheelDeltaKind::Notched) {
    HandleScrollInput<ui_test::TestInputAction> route;
    route.once(0.f);
    route.context = &h.context();
    input::reset_wheel_routing();
    testing::input_injector::set_mouse_wheel(0, dy, kind);
    route.for_each_with(*outer, outer->get<UIComponent>(), out(), FRAME);
    route.for_each_with(*inner, inner->get<UIComponent>(), in(), FRAME);
    route.after(FRAME);
  }
  void settle(HasScrollView &sv, int frames = 600) {
    for (int i = 0; i < frames; ++i) sv.ease_scroll(FRAME);
  }
};

HasScrollView bare() {
  HasScrollView sv;
  sv.content_size = {0, 1000};
  sv.viewport_size = {{200, 200}};
  return sv;
}

} // namespace

TEST(a_view_that_asks_for_nothing_moves_as_it_did) {
  Views v;
  v.wheel(-1);
  CHECK_APPROX(v.in().scroll_target.y, 20.f);
  v.in().ease_scroll(FRAME);
  CHECK_APPROX(v.in().scroll_offset.y, 20.f); // snapped, no carry
  CHECK(v.in().scroll_velocity.y == 0.f);
  // And an edge still chains, which is the behaviour rubber changes.
  v.in().scroll_to({0, 400});
  v.wheel(-1);
  CHECK_APPROX(v.out().scroll_target.y, 20.f);
  CHECK_APPROX(v.in().scroll_offset.y, 400.f);
}

TEST(momentum_carries_a_notch_and_then_decays) {
  Views v{ComponentConfig{}.with_scroll_momentum()};
  CHECK(v.in().scroll_momentum); // the config reached the entity
  v.wheel(-3);
  CHECK_APPROX(v.in().scroll_target.y, 60.f);
  CHECK(v.in().scroll_velocity.y > 0.f);
  // The wheel alone did not teleport anything; the velocity does the work.
  CHECK_APPROX(v.in().scroll_offset.y, 0.f);

  float previous_speed = v.in().scroll_velocity.y;
  float previous_offset = 0.f;
  bool decaying = true, advancing = true, overshot = false;
  for (int i = 0; i < 30; ++i) {
    v.in().ease_scroll(FRAME);
    if (v.in().scroll_velocity.y > previous_speed + 0.01f) decaying = false;
    if (v.in().scroll_offset.y < previous_offset) advancing = false;
    if (v.in().scroll_offset.y > 60.f) overshot = true;
    previous_speed = v.in().scroll_velocity.y;
    previous_offset = v.in().scroll_offset.y;
  }
  CHECK(decaying);
  CHECK(advancing);
  CHECK(!overshot);
  v.settle(v.in());
  CHECK(v.in().scroll_offset.y == 60.f); // exact, no sub-pixel redraw
  CHECK(v.in().scroll_velocity.y == 0.f);
}

TEST(notches_add_up_and_a_reverse_notch_brakes) {
  Views v{ComponentConfig{}.with_scroll_momentum()};
  v.wheel(-1);
  const float one = v.in().scroll_velocity.y;
  v.wheel(-1);
  CHECK(v.in().scroll_velocity.y > one);
  const float two = v.in().scroll_velocity.y;
  v.wheel(1);
  CHECK(v.in().scroll_velocity.y < two);
  CHECK_APPROX(v.in().scroll_target.y, 20.f);
}

TEST(a_time_constant_is_wall_clock_at_any_refresh_rate) {
  HasScrollView slow = bare(), fast = bare();
  slow.scroll_time_constant_s = 0.1f;
  fast.scroll_time_constant_s = 0.1f;
  slow.scroll_target.y = fast.scroll_target.y = 400.f;
  for (int i = 0; i < 6; ++i) slow.ease_scroll(1.f / 60.f);   // 0.1s
  for (int i = 0; i < 24; ++i) fast.ease_scroll(1.f / 240.f); // 0.1s
  CHECK(std::abs(slow.scroll_offset.y - fast.scroll_offset.y) < 1.f);
  // One time constant is 63% of the way, which is what the name promises.
  CHECK(std::abs(slow.scroll_offset.y - 400.f * 0.632f) < 4.f);

  // Momentum's spring is solved, not stepped, so a long frame agrees too.
  HasScrollView a = bare(), b = bare();
  a.scroll_momentum = b.scroll_momentum = true;
  a.glide_to({0, 400});
  b.glide_to({0, 400});
  a.ease_scroll(0.1f);
  for (int i = 0; i < 12; ++i) b.ease_scroll(0.1f / 12.f);
  CHECK(std::abs(a.scroll_offset.y - b.scroll_offset.y) < 1.f);
}

TEST(a_precise_delta_is_not_eased_twice) {
  Views v{ComponentConfig{}
              .with_scroll_smoothing(0.1f)
              .with_trackpad_bypassing_smoothing()};
  v.wheel(-2, WheelDeltaKind::Precise);
  // Landed on the offset in the same frame the OS delivered it.
  CHECK_APPROX(v.in().scroll_offset.y, 40.f);
  CHECK_APPROX(v.in().scroll_target.y, 40.f);

  // The notched wheel beside it still gets the smoothing the view asked for.
  v.wheel(-2, WheelDeltaKind::Notched);
  CHECK_APPROX(v.in().scroll_target.y, 80.f);
  CHECK(v.in().scroll_offset.y < 60.f);
}

TEST(rubber_absorbs_the_edge_and_springs_back) {
  Views v{ComponentConfig{}.with_rubber_band()};
  v.in().scroll_to({0, 400}); // at its end
  v.wheel(-5);                // 100px of wheel into the wall
  const float first = v.in().scroll_offset.y - 400.f;
  CHECK(first > 0.f);
  CHECK(first < 100.f);                    // resistance, not free travel
  CHECK_APPROX(v.in().scroll_target.y, 400.f);
  CHECK_APPROX(v.out().scroll_target.y, 0.f); // absorbed, not chained

  // The content measure clamps every frame; that must not eat the stretch.
  v.in().clamp_scroll();
  CHECK(v.in().scroll_offset.y > 400.f);

  v.wheel(-5);
  const float second = v.in().scroll_offset.y - 400.f - first;
  CHECK(second > 0.f);
  CHECK(second < first); // the same flick stretches less the second time

  float previous = v.in().scroll_offset.y;
  bool returning = true;
  for (int i = 0; i < 20; ++i) {
    v.in().ease_scroll(FRAME);
    if (v.in().scroll_offset.y > previous + 0.01f) returning = false;
    previous = v.in().scroll_offset.y;
  }
  CHECK(returning);
  v.settle(v.in());
  CHECK(v.in().scroll_offset.y == 400.f);

  // The top edge is the same story, and a jump still means where it says.
  v.in().scroll_to({0, 0});
  v.wheel(5);
  CHECK(v.in().scroll_offset.y < 0.f);
  v.in().scroll_to({0, 9999});
  CHECK(v.in().scroll_offset.y == 400.f);
}

TEST(rubber_does_not_teleport_a_view_still_easing_to_the_end) {
  Views v{ComponentConfig{}.with_rubber_band().with_scroll_smoothing(0.1f)};
  v.in().scroll_target.y = 400.f; // target at the end, offset far behind
  v.wheel(-1);
  CHECK(v.in().scroll_offset.y < 100.f);
}

TEST(glide_to_animates_a_snapping_view_and_retargets) {
  Views v;
  frame_loop::reset_stats();
  v.in().glide_to({0, 400});
  CHECK(frame_loop::stats().requests > 0); // it wakes an on-demand loop
  v.in().ease_scroll(FRAME);
  CHECK(v.in().scroll_offset.y > 0.f);
  CHECK(v.in().scroll_offset.y < 400.f); // a glide, despite snapping
  for (int i = 0; i < 10; ++i) v.in().ease_scroll(FRAME);
  const float speed = v.in().scroll_velocity.y;
  CHECK(speed > 0.f);
  // Changing your mind keeps the velocity, so the path bends.
  v.in().glide_to({0, 100});
  CHECK(v.in().scroll_velocity.y == speed);
  v.settle(v.in());
  CHECK(v.in().scroll_offset.y == 100.f);
  CHECK(!v.in().scroll_gliding);

  // Past the end clamps rather than gliding somewhere unreachable.
  v.in().glide_to({0, 9999});
  CHECK_APPROX(v.in().scroll_target.y, 400.f);
}

TEST(an_unfinished_ease_keeps_asking_for_frames_and_a_settled_one_stops) {
  HasScrollView sv = bare();
  sv.scroll_smoothing = 0.1f;
  sv.scroll_target.y = 400.f;
  frame_loop::reset_stats();
  sv.ease_scroll(FRAME);
  CHECK(frame_loop::frame_requested());
  for (int i = 0; i < 600; ++i) sv.ease_scroll(FRAME);
  frame_loop::reset_stats();
  sv.ease_scroll(FRAME);
  CHECK(!frame_loop::frame_requested());
}

TEST(instant_motion_lands_everything_at_once) {
  Views v{ComponentConfig{}.with_scroll_momentum().with_rubber_band()};
  v.in().scroll_to({0, 400});
  v.wheel(-5);
  CHECK(v.in().scroll_offset.y > 400.f);
  motion::set_instant(true);
  v.in().ease_scroll(FRAME);
  CHECK(v.in().scroll_offset.y == 400.f); // no stretch to watch return
  v.in().glide_to({0, 100});
  v.in().ease_scroll(FRAME);
  CHECK(v.in().scroll_offset.y == 100.f);
  CHECK(v.in().scroll_velocity.y == 0.f);
}

TEST(a_direct_write_still_wins_over_the_physics) {
  Views v{ComponentConfig{}.with_scroll_momentum()};
  v.wheel(-5);
  for (int i = 0; i < 10; ++i) v.in().ease_scroll(FRAME);
  v.in().scroll_offset = {0, 0}; // how the apps write scroll-to-top
  v.in().ease_scroll(FRAME);
  CHECK(v.in().scroll_offset.y == 0.f);
}

TEST(scroll_options_merge_one_field_at_a_time) {
  ComponentConfig base = ComponentConfig{}.with_scroll_smoothing(0.2f).with_rubber_band();
  ComponentConfig merged = base.apply_overrides(ComponentConfig{}.with_scroll_momentum());
  HasScrollView sv;
  merged.scroll_options.apply_to(sv);
  CHECK_APPROX(sv.scroll_smoothing, 0.2f);
  CHECK(sv.rubber_band);
  CHECK(sv.scroll_momentum);
}

int main() { return ui_test::run_registered_tests("scroll physics"); }
