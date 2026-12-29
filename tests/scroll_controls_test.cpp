// Scroll controls and hooks (WMT:653-655, 657, 659-660, WM:1505, D23):
// Page/Home/End, progress and viewport hooks, a grabbable bar, pointer
// release velocity, the invert and sync config doors, a Size speed.
//
// Everything runs the real systems on a real tree. The bar cases press the
// pointer where the bar is drawn, because a hit thickness that only exists
// in a geometry function is not a bar anyone can grab.

#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
namespace inj = testing::input_injector;

namespace {
constexpr float FRAME = 1.f / 60.f;

struct Scene {
  ui_test::ImmTestHarness h;
  Entity *view = nullptr;
  Entity *other = nullptr;
  std::vector<EntityID> rows;

  explicit Scene(const ComponentConfig &extra = {}, bool second = false,
                 const ComponentConfig &second_extra = {}) {
    testing::test_input::detail::test_mode = true;
    inj::reset_all();
    h.begin_frame();
    ComponentConfig cfg = extra;
    cfg.with_size({pixels(200), pixels(100)})
        .with_absolute_position(0, 0)
        .with_overflow(Overflow::Scroll, Axis::Y);
    auto v = div(h.context(), mk(h.root(), 0), cfg);
    view = &v.ent();
    for (int i = 0; i < 10; ++i) {
      auto row = div(h.context(), mk(v.ent(), i),
                     ComponentConfig{}.with_size({pixels(200), pixels(50)}));
      rows.push_back(row.ent().id);
    }
    if (second) {
      ComponentConfig cfg2 = second_extra;
      cfg2.with_size({pixels(200), pixels(100)})
          .with_absolute_position(220, 0)
          .with_overflow(Overflow::Scroll, Axis::Y);
      auto o = div(h.context(), mk(h.root(), 1), cfg2);
      other = &o.ent();
      div(h.context(), mk(o.ent(), 0),
          ComponentConfig{}.with_size({pixels(200), pixels(300)}));
    }
    h.layout_only();
    sv().content_size = {200, 500}; // 400 of travel, page is 100
    if (other) other->get<HasScrollView>().content_size = {200, 300};
    h.context().mouse.pos = {50, 50};
    frame(); // measure viewports the way a real frame does
  }
  ~Scene() {
    inj::reset_all();
    testing::test_input::detail::test_mode = false;
    input::reset_wheel_routing();
    motion::set_instant(false);
  }
  HasScrollView &sv() { return view->get<HasScrollView>(); }

  void frame(float dy = 0.f) {
    HandleScrollInput<ui_test::TestInputAction> sys;
    sys.once(0.f);
    sys.context = &h.context();
    input::reset_wheel_routing();
    inj::set_mouse_wheel(0, dy);
    sys.for_each_with(*view, view->get<UIComponent>(), sv(), FRAME);
    if (other)
      sys.for_each_with(*other, other->get<UIComponent>(),
                        other->get<HasScrollView>(), FRAME);
    sys.after(FRAME);
    SyncScrollViews sync;
    sync.once(0.f);
    sync.for_each_with(*view, sv(), FRAME);
    if (other) sync.for_each_with(*other, other->get<HasScrollView>(), FRAME);
    sync.after(FRAME);
  }
  void key(ui_test::TestInputAction action) {
    h.context().last_action = action;
    frame();
    h.context().last_action = ui_test::TestInputAction::None;
  }
  void settle() {
    for (int i = 0; i < 600; ++i) sv().ease_scroll(FRAME);
  }
  void scrollbar_frame() {
    HandleScrollbarDrag<ui_test::TestInputAction> drag;
    drag.once(0.f);
    drag.context = &h.context();
    drag.for_each_with(*view, view->get<UIComponent>(), sv(), FRAME);
  }
};
} // namespace

TEST(page_home_and_end_move_the_view_under_the_pointer) {
  Scene s{ComponentConfig{}.with_keyboard_scroll()};
  s.key(ui_test::TestInputAction::ScrollPageDown);
  CHECK_APPROX(s.sv().scroll_target.y, 100.f); // one viewport
  s.key(ui_test::TestInputAction::ScrollPageDown);
  CHECK_APPROX(s.sv().scroll_target.y, 200.f);
  s.key(ui_test::TestInputAction::ScrollPageUp);
  CHECK_APPROX(s.sv().scroll_target.y, 100.f);
  s.key(ui_test::TestInputAction::ScrollEnd);
  CHECK_APPROX(s.sv().scroll_target.y, 400.f);
  s.key(ui_test::TestInputAction::ScrollPageDown);
  CHECK_APPROX(s.sv().scroll_target.y, 400.f); // clamped, not past it
  s.key(ui_test::TestInputAction::ScrollHome);
  CHECK_APPROX(s.sv().scroll_target.y, 0.f);
  s.settle();
  CHECK(s.sv().scroll_offset.y == 0.f);
}

TEST(the_keys_stay_with_the_app_or_the_focused_field) {
  // Not opted in: nothing happens and the action is not consumed.
  Scene plain;
  plain.h.context().last_action = ui_test::TestInputAction::ScrollPageDown;
  plain.frame();
  CHECK_APPROX(plain.sv().scroll_target.y, 0.f);
  CHECK(plain.h.context().last_action ==
        ui_test::TestInputAction::ScrollPageDown);

  Scene s{ComponentConfig{}.with_keyboard_scroll()};
  // Focus in a field inside the view: Home means line start, not scroll.
  Entity &field = UICollectionHolder::getEntityForID(s.rows[0]).asE();
  field.addComponentIfMissing<ConsumesDirectionalInput>();
  s.h.context().focus_id = field.id;
  s.key(ui_test::TestInputAction::ScrollEnd);
  CHECK_APPROX(s.sv().scroll_target.y, 0.f);

  // Focus on an ordinary row chooses its scroll ancestor, pointer elsewhere.
  field.removeComponentIfExists<ConsumesDirectionalInput>();
  s.h.context().mouse.pos = {700, 500};
  s.key(ui_test::TestInputAction::ScrollPageDown);
  CHECK_APPROX(s.sv().scroll_target.y, 100.f);
}

TEST(progress_and_entering_rows_report_what_is_on_screen) {
  std::vector<EntityID> entered;
  std::vector<float> progress;
  Scene s{ComponentConfig{}
              .with_on_enter_viewport(
                  [&](EntityID id) { entered.push_back(id); })
              .with_on_scroll_progress(
                  [&](Vector2Type p) { progress.push_back(p.y); })};
  // Rows are 50 tall in a 100 viewport.
  CHECK(entered.size() == 2);
  CHECK(!progress.empty() && progress.back() == 0.f);
  s.frame();
  CHECK(entered.size() == 2); // still visible is not entering again

  s.sv().scroll_to({0, 100});
  s.frame();
  CHECK(entered.size() == 4);
  CHECK(entered[2] == s.rows[2]);
  CHECK(std::abs(progress.back() - 0.25f) < 0.01f);
  CHECK(std::abs(s.sv().scroll_progress().y - 0.25f) < 0.01f);

  s.sv().scroll_to({0, 400});
  s.frame();
  CHECK(progress.back() == 1.f);
  // A jump does not announce the rows it flew past.
  CHECK(std::find(entered.begin(), entered.end(), s.rows[5]) == entered.end());
}

TEST(the_hit_margin_grabs_the_thumb_and_hover_is_known) {
  Scene s{ComponentConfig{}
              .with_scrollbar_hit_thickness(pixels(16))
              .with_scrollbar_hover_thickness(pixels(10))};
  // Drawn 6-ish at the right edge; 12px in is margin, not bar.
  s.h.context().mouse.pos = {188, 10};
  s.scrollbar_frame();
  CHECK(s.sv().scrollbar_hovered_vertical);
  s.h.context().mouse.just_pressed = true;
  s.h.context().mouse.left_down = true;
  s.scrollbar_frame();
  CHECK(s.sv().dragging_scrollbar);
  CHECK_APPROX(s.sv().scroll_offset.y, 0.f); // grabbed, did not jump
  s.h.context().mouse.just_pressed = false;
  s.h.context().mouse.pos = {188, 60};
  s.scrollbar_frame();
  CHECK(s.sv().scroll_offset.y > 100.f); // and the drag really scrolls

  // The default margin is h720(16) now, so an unconfigured view grabs it
  // too; stating the drawn size is how a view asks for the old behaviour.
  Scene plain{ComponentConfig{}.with_scrollbar_hit_thickness(h720(6))};
  plain.h.context().mouse.pos = {188, 10};
  plain.h.context().mouse.just_pressed = true;
  plain.h.context().mouse.left_down = true;
  plain.scrollbar_frame();
  CHECK(!plain.sv().dragging_scrollbar);
  CHECK(!plain.sv().scrollbar_hovered_vertical);
}

TEST(a_throw_has_a_release_velocity_and_a_held_still_drag_does_not) {
  testing::test_input::detail::test_mode = true;
  inj::reset_all();
  MousePointerState m;
  inj::set_mouse_position(0, 0);
  m.update(FRAME, -1);
  inj::detail::mouse.left_down = true;
  for (int i = 1; i <= 6; ++i) {
    inj::set_mouse_position(i * 10.f, i * 5.f);
    m.update(FRAME, -1);
  }
  CHECK(m.pointer_history.size() >= 2);
  inj::detail::mouse.left_down = false;
  inj::set_mouse_position(70, 35);
  m.update(FRAME, -1);
  CHECK(m.just_released);
  CHECK(m.release_velocity.x > 400.f); // ~600px/s of actual movement
  CHECK(m.release_velocity.y > 200.f);

  // Move fast, hold still past the window, let go: no throw.
  inj::detail::mouse.left_down = true;
  inj::set_mouse_position(200, 35);
  m.update(FRAME, -1);
  for (int i = 0; i < 12; ++i) m.update(FRAME, -1);
  inj::detail::mouse.left_down = false;
  m.update(FRAME, -1);
  CHECK(std::abs(m.release_velocity.x) < 1.f);

  // Four-times time scale makes one tick two thirds of the window. The
  // release frame is stationary, but the throw before it still counts.
  constexpr float COARSE = 4.f / 60.f;
  inj::detail::mouse.left_down = true;
  inj::set_mouse_position(0, 0);
  m.update(COARSE, -1);
  inj::set_mouse_position(0, 50);
  m.update(COARSE, -1);
  inj::set_mouse_position(0, 120);
  m.update(COARSE, -1);
  m.update(COARSE, -1); // command settling, as an e2e drag sees it
  inj::detail::mouse.left_down = false;
  m.update(COARSE, -1);
  CHECK(m.release_velocity.y > 300.f);
  inj::reset_all();
  testing::test_input::detail::test_mode = false;
}

TEST(invert_sync_and_a_size_speed_have_config_doors) {
  Scene inverted{ComponentConfig{}.with_invert_scroll()};
  inverted.sv().scroll_to({0, 100});
  inverted.frame(-1);
  CHECK_APPROX(inverted.sv().scroll_target.y, 80.f);

  // Screen is 600 tall here, so h720(24) is 20 and h720(48) is 40.
  Scene sized{ComponentConfig{}.with_scroll_speed(h720(48))};
  sized.frame(-1);
  CHECK_APPROX(sized.sv().scroll_target.y, 40.f);

  Scene synced{ComponentConfig{}.with_scroll_sync_group(7), true,
               ComponentConfig{}.with_scroll_sync_group(7)};
  synced.frame(-5);
  CHECK_APPROX(synced.sv().scroll_target.y, 100.f);
  CHECK_APPROX(synced.other->get<HasScrollView>().scroll_target.y, 100.f);
  // The follower still clamps to its own shorter content.
  synced.sv().scroll_to({0, 400});
  synced.frame();
  CHECK_APPROX(synced.other->get<HasScrollView>().scroll_target.y, 200.f);
}

TEST(the_default_bar_is_six_drawn_and_sixteen_to_grab) {
  Scene s;
  const auto m = scrollbar_metrics(s.sv(), ScalingMode::Proportional, 720.f);
  CHECK_APPROX(m.thickness, 6.f);
  CHECK_APPROX(m.hit_thickness, 16.f);
  CHECK_APPROX(m.hover_thickness, 6.f); // widening stays opt-in
  // And a press 12px in from the edge really does take the thumb.
  s.h.context().mouse.pos = {188, 10};
  s.h.context().mouse.just_pressed = true;
  s.h.context().mouse.left_down = true;
  s.scrollbar_frame();
  CHECK(s.sv().dragging_scrollbar);
}

int main() { return ui_test::run_registered_tests("scroll controls"); }
