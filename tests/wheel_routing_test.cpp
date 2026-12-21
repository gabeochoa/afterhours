// Gap #656: somebody owns a wheel event.
//
// Nested views in a real tree, offered the same notch in visit order the
// entity list gives -- outer first -- because routing that only works when
// the inner view happens to be visited first is the bug with extra steps.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/text_input/text_area.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

struct Nested {
  ui_test::ImmTestHarness h;
  Entity *outer = nullptr;
  Entity *inner = nullptr;

  Nested(Axis inner_axis = Axis::Y, Axis outer_axis = Axis::Y) {
    testing::test_input::detail::test_mode = true;
    testing::input_injector::reset_all();
    h.begin_frame();
    auto o = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}
                     .with_size({pixels(300), pixels(300)})
                     .with_absolute_position(0, 0)
                     .with_overflow(Overflow::Scroll, outer_axis));
    auto i = div(h.context(), mk(o.ent(), 0),
                 ComponentConfig{}
                     .with_size({pixels(200), pixels(100)})
                     .with_overflow(Overflow::Scroll, inner_axis));
    h.layout_only();
    outer = &o.ent();
    inner = &i.ent();
    // Outer can travel 700, inner 400, at the default 20 a notch.
    outer->get<HasScrollView>().content_size = {1000, 1000};
    inner->get<HasScrollView>().content_size = {600, 500};
    h.context().mouse.pos = {50, 50};
  }
  ~Nested() {
    testing::input_injector::reset_all();
    testing::test_input::detail::test_mode = false;
    input::reset_wheel_routing();
  }
  HasScrollView &in() { return inner->get<HasScrollView>(); }
  HasScrollView &out() { return outer->get<HasScrollView>(); }

  void wheel(float dx, float dy, Entity *also = nullptr) {
    HandleScrollInput<ui_test::TestInputAction> route;
    route.once(0.f);
    route.context = &h.context();
    input::reset_wheel_routing();
    testing::input_injector::set_mouse_wheel(dx, dy);
    // Outer first, as the entity list has them.
    route.for_each_with(*outer, outer->get<UIComponent>(), out(), 1.f / 60.f);
    route.for_each_with(*inner, inner->get<UIComponent>(), in(), 1.f / 60.f);
    if (also)
      route.for_each_with(*also, also->get<UIComponent>(),
                          also->get<HasScrollView>(), 1.f / 60.f);
    route.after(1.f / 60.f);
  }
};

} // namespace

TEST(the_innermost_view_takes_the_notch) {
  Nested n;
  n.wheel(0, -1);
  CHECK_APPROX(n.in().scroll_target.y, 20.f);
  CHECK_APPROX(n.out().scroll_target.y, 0.f);
  CHECK_APPROX(input::wheel_remaining().y, 0.f);
}

TEST(what_the_inner_view_cannot_use_chains_outward) {
  Nested n;
  // Ten pixels from its end, offered twenty.
  n.in().scroll_offset = n.in().scroll_target = {0, 390};
  n.in().last_eased_offset = {0, 390};
  n.wheel(0, -1);
  CHECK_APPROX(n.in().scroll_target.y, 400.f);
  CHECK_APPROX(n.out().scroll_target.y, 10.f);

  // At its end, the whole notch is the outer view's.
  n.wheel(0, -1);
  CHECK_APPROX(n.in().scroll_target.y, 400.f);
  CHECK_APPROX(n.out().scroll_target.y, 30.f);

  // And back the other way the inner view has room again, so it takes it.
  n.wheel(0, 1);
  CHECK_APPROX(n.in().scroll_target.y, 380.f);
  CHECK_APPROX(n.out().scroll_target.y, 30.f);
}

TEST(each_axis_is_routed_on_its_own) {
  // A wide table inside a transcript: the horizontal half of a flick is
  // the table's, the vertical half is not its to swallow.
  Nested n(Axis::X, Axis::Y);
  n.wheel(-1, -1);
  CHECK_APPROX(n.in().scroll_target.x, 20.f);
  CHECK_APPROX(n.in().scroll_target.y, 0.f);
  CHECK_APPROX(n.out().scroll_target.y, 20.f);
}

TEST(shift_turns_the_route_horizontal_once) {
  Nested n(Axis::Y, Axis::X);
  testing::input_injector::set_key_held(keys::LEFT_SHIFT);
  n.wheel(0, -1);
  CHECK_APPROX(n.in().scroll_target.y, 0.f);
  CHECK_APPROX(n.out().scroll_target.x, 20.f);
  CHECK_APPROX(input::wheel_remaining().y, 0.f);
}

TEST(an_overlay_wins_over_the_deep_view_under_it) {
  Nested n;
  Entity *overlay = nullptr;
  {
    auto o = div(n.h.context(), mk(n.h.root(), 1),
                 ComponentConfig{}
                     .with_size({pixels(200), pixels(100)})
                     .with_absolute_position(0, 0)
                     .with_render_layer(50)
                     .with_overflow(Overflow::Scroll, Axis::Y));
    overlay = &o.ent();
  }
  n.h.layout_only();
  overlay->get<HasScrollView>().content_size = {200, 500};
  n.wheel(0, -1, overlay);
  CHECK_APPROX(overlay->get<HasScrollView>().scroll_target.y, 20.f);
  CHECK_APPROX(n.in().scroll_target.y, 0.f);
  CHECK_APPROX(n.out().scroll_target.y, 0.f);
}

TEST(a_hand_rolled_rail_claims_what_it_can_use) {
  Nested n;
  input::reset_wheel_routing();
  testing::input_injector::set_mouse_wheel(0, -2);
  // The rail, during the build: half a notch of room, and a claim against
  // the direction the wheel is going takes nothing.
  CHECK_APPROX(input::claim_wheel({0.f, 1.f}).y, 0.f);
  CHECK_APPROX(input::claim_wheel({0.f, -0.5f}).y, -0.5f);
  CHECK_APPROX(input::claim_wheel({0.f, -99.f}).y, -1.5f);
  CHECK_APPROX(input::wheel_remaining().y, 0.f);

  // A partial claim leaves the rest for the views behind it.
  input::reset_wheel_routing();
  testing::input_injector::set_mouse_wheel(0, -2);
  input::claim_wheel({0.f, -0.5f});
  HandleScrollInput<ui_test::TestInputAction> route;
  route.once(0.f);
  route.context = &n.h.context();
  route.for_each_with(*n.outer, n.outer->get<UIComponent>(), n.out(),
                      1.f / 60.f);
  route.for_each_with(*n.inner, n.inner->get<UIComponent>(), n.in(),
                      1.f / 60.f);
  route.after(1.f / 60.f);
  CHECK_APPROX(n.in().scroll_target.y, 30.f);
  CHECK_APPROX(n.out().scroll_target.y, 0.f);
}

TEST(a_text_area_is_in_the_same_bargain) {
  ui_test::ImmTestHarness h;
  testing::test_input::detail::test_mode = true;
  testing::input_injector::reset_all();
  std::string text;
  for (int i = 0; i < 30; ++i)
    text += "a line of the draft\n";
  Entity *outer = nullptr;
  Entity *area = nullptr;
  const auto build = [&] {
    h.begin_frame();
    auto o = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}
                     .with_size({pixels(300), pixels(300)})
                     .with_absolute_position(0, 0)
                     .with_overflow(Overflow::Scroll, Axis::Y));
    outer = &o.ent();
    area = &text_input::text_area(
                h.context(), mk(o.ent(), 0), text,
                ComponentConfig{}
                    .with_size({pixels(200), pixels(80)})
                    .with_line_height(pixels(20.f)))
                .ent();
    h.layout_only();
    outer->get<HasScrollView>().content_size = {300, 1000};
  };
  build();
  h.context().mouse.pos = {50, 40};
  auto &state = area->get<text_input::HasTextAreaState>();
  // A fresh field is scrolled to its caret at the end of the draft.
  state.cursor_position = 0;
  state.scroll_offset_y = 0.f;
  state.last_scroll_cursor_position.reset();
  build();
  CHECK_APPROX(state.scroll_offset_y, 0.f);

  const auto frame = [&](float dy) {
    input::reset_wheel_routing();
    testing::input_injector::set_mouse_wheel(0, dy);
    build(); // the field claims during the build
    HandleScrollInput<ui_test::TestInputAction> route;
    route.once(0.f);
    route.context = &h.context();
    route.for_each_with(*outer, outer->get<UIComponent>(),
                        outer->get<HasScrollView>(), 1.f / 60.f);
    route.after(1.f / 60.f);
  };

  frame(-1);
  CHECK(state.scroll_offset_y > 0.f);
  CHECK_APPROX(outer->get<HasScrollView>().scroll_target.y, 0.f);

  // At its end the field hands the notch to the transcript behind it.
  state.scroll_offset_y = 100000.f; // clamped by the build to its real end
  frame(0);
  const float end = state.scroll_offset_y;
  frame(-1);
  CHECK_APPROX(state.scroll_offset_y, end);
  CHECK(outer->get<HasScrollView>().scroll_target.y > 0.f);

  testing::input_injector::reset_all();
  testing::test_input::detail::test_mode = false;
  input::reset_wheel_routing();
}

TEST(a_view_that_inverts_takes_the_same_wheel) {
  Nested n;
  n.in().invert_scroll = true;
  n.in().scroll_offset = n.in().scroll_target = {0, 100};
  n.in().last_eased_offset = {0, 100};
  n.wheel(0, -1);
  CHECK_APPROX(n.in().scroll_target.y, 80.f);
  CHECK_APPROX(n.out().scroll_target.y, 0.f);
}

int main() { return ui_test::run_registered_tests("wheel routing"); }
