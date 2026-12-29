#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

TEST(input_gates_block_wheel_and_thumb_dragging) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto view = div(h.context(), mk(h.root(), 0), ComponentConfig{}
      .with_size({pixels(200), pixels(100)})
      .with_overflow(Overflow::Scroll, Axis::Y));
  auto foreground = div(h.context(), mk(h.root(), 1), ComponentConfig{}
      .with_size({pixels(200), pixels(100)})
      .with_absolute_position(0, 0).with_overflow(Overflow::Scroll, Axis::Y));
  h.layout_only();
  auto &entity = view.ent();
  auto &cmp = entity.get<UIComponent>();
  auto &scroll = entity.get<HasScrollView>();
  scroll.content_size = {400, 500};
  scroll.viewport_size = {200, 100};
  scroll.horizontal_enabled = true;
  const auto rect = cmp.rect();
  h.context().mouse.pos = {rect.x + 50, rect.y + 50};
  auto &front_scroll = foreground.ent().get<HasScrollView>();
  front_scroll.content_size = {400, 500};
  front_scroll.horizontal_enabled = true;
  h.context().add_input_gate("modal", [id = foreground.ent().id](EntityID candidate) {
    return candidate == id;
  });
  HandleScrollInput<ui_test::TestInputAction> wheel;
  testing::test_input::detail::test_mode = true;
  testing::input_injector::reset_all();
  // Both views offered the same notch, as a frame offers them: the gated
  // one is not a candidate, so the foreground takes the whole wheel.
  const auto route = [&] {
    wheel.once(0.f);
    wheel.context = &h.context();
    input::reset_wheel_routing();
    testing::input_injector::set_mouse_wheel(-1, -2);
    wheel.for_each_with(entity, cmp, scroll, 1.f / 60.f);
    wheel.for_each_with(foreground.ent(), foreground.ent().get<UIComponent>(),
                        front_scroll, 1.f / 60.f);
    wheel.after(1.f / 60.f);
  };
  route();
  CHECK_APPROX(scroll.scroll_target.x, 0);
  CHECK_APPROX(scroll.scroll_target.y, 0);
  CHECK(front_scroll.scroll_target.x > 0);
  CHECK(front_scroll.scroll_target.y > 0);
  h.context().remove_input_gate("modal");
  // Ungated, the same notch is somebody's: these two are siblings at one
  // layer and depth, so the route gives it to one of them and not both.
  const float front_before = front_scroll.scroll_target.y;
  route();
  CHECK(scroll.scroll_target.y > 0 ||
        front_scroll.scroll_target.y > front_before);
  CHECK(!(scroll.scroll_target.y > 0 &&
          front_scroll.scroll_target.y > front_before));
  testing::input_injector::reset_all();
  testing::test_input::detail::test_mode = false;
  scroll.scroll_offset = scroll.scroll_target = {0, 0};

  HandleScrollbarDrag<ui_test::TestInputAction> drag;
  drag.context = &h.context();
  const auto metrics = scrollbar_metrics(scroll, cmp.resolved_scaling_mode,
                                          h.context().screen_height);
  const auto geometry = scrollbar_geometry(scroll, rect, true,
                                            metrics.thickness, metrics.min_thumb);
  h.context().mouse.pos = {geometry.thumb.x + geometry.thumb.width / 2,
                           geometry.thumb.y + geometry.thumb.height / 2};
  h.context().mouse.just_pressed = true;
  h.context().mouse.left_down = true;
  h.context().add_input_gate("modal", [](EntityID) { return false; });
  drag.for_each_with(entity, cmp, scroll, 0);
  CHECK(!scroll.dragging_scrollbar);
  h.context().remove_input_gate("modal");
  drag.for_each_with(entity, cmp, scroll, 0);
  CHECK(scroll.dragging_scrollbar);
  h.context().mouse.just_pressed = false;
  h.context().mouse.pos.y += 30;
  h.context().add_input_gate("modal", [](EntityID) { return false; });
  drag.for_each_with(entity, cmp, scroll, 0);
  CHECK(!scroll.dragging_scrollbar);
  CHECK_APPROX(scroll.scroll_offset.y, 0);
}

TEST(an_inert_or_ignored_scroll_view_takes_no_wheel_or_thumb) {
  // ResolveHitTarget honoured the opt-outs from the start. The wheel and
  // the scrollbar read the pointer themselves and didn't, so a screen
  // fading out under an inert panel still scrolled.
  ui_test::ImmTestHarness h;
  const auto build = [&](bool inert, bool ignore) {
    h.begin_frame();
    auto panel = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(300), pixels(140)})
                         .with_absolute_position(0, 0)
                         .with_inert(inert));
    auto view = div(h.context(), mk(panel.ent(), 0),
                    ComponentConfig{}
                        .with_size({pixels(200), pixels(100)})
                        .with_overflow(Overflow::Scroll, Axis::Y)
                        .with_ignore_pointer_events(ignore));
    h.layout_only();
    auto &scroll = view.ent().get<HasScrollView>();
    scroll.content_size = {200, 500};
    scroll.viewport_size = {200, 100};
    scroll.scroll_offset = scroll.scroll_target = {0, 0};
    scroll.dragging_scrollbar = false;
    const auto rect = view.ent().get<UIComponent>().rect();
    h.context().mouse.pos = {rect.x + 50, rect.y + 50};
    return view.ent().id;
  };
  const auto wheel = [&](EntityID id) {
    Entity &e = UICollectionHolder::getEntityForIDEnforce(id);
    HandleScrollInput<ui_test::TestInputAction> sys;
    sys.once(0.f);
    sys.context = &h.context();
    testing::test_input::detail::test_mode = true;
    testing::input_injector::reset_all();
    input::reset_wheel_routing();
    testing::input_injector::set_mouse_wheel(0, -2);
    sys.for_each_with(e, e.get<UIComponent>(), e.get<HasScrollView>(),
                      1.f / 60.f);
    // The wheel is routed in after(), once every candidate is known.
    sys.after(1.f / 60.f);
    testing::input_injector::reset_all();
    testing::test_input::detail::test_mode = false;
    return e.get<HasScrollView>().scroll_target.y;
  };
  const auto grab_thumb = [&](EntityID id) {
    Entity &e = UICollectionHolder::getEntityForIDEnforce(id);
    auto &cmp = e.get<UIComponent>();
    auto &scroll = e.get<HasScrollView>();
    const auto metrics = scrollbar_metrics(scroll, cmp.resolved_scaling_mode,
                                           h.context().screen_height);
    const auto g = scrollbar_geometry(scroll, cmp.rect(), true,
                                      metrics.thickness, metrics.min_thumb);
    h.context().mouse.pos = {g.thumb.x + g.thumb.width / 2,
                             g.thumb.y + g.thumb.height / 2};
    h.context().mouse.just_pressed = true;
    h.context().mouse.left_down = true;
    HandleScrollbarDrag<ui_test::TestInputAction> drag;
    drag.context = &h.context();
    drag.for_each_with(e, cmp, scroll, 0.f);
    h.context().mouse.just_pressed = false;
    h.context().mouse.left_down = false;
    return scroll.dragging_scrollbar;
  };

  CHECK_APPROX(wheel(build(true, false)), 0.f);
  CHECK(!grab_thumb(build(true, false)));
  CHECK_APPROX(wheel(build(false, true)), 0.f);
  CHECK(!grab_thumb(build(false, true)));
  // The same geometry without an opt-out scrolls and drags, so the checks
  // above measure the flag and not the layout.
  CHECK(wheel(build(false, false)) > 0.f);
  CHECK(grab_thumb(build(false, false)));
}

int main() { return ui_test::run_registered_tests("scroll input gates"); }
