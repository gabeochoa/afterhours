// progress_motion_test.cpp
// Opt-in value motion for progress_bar / circular_progress, the skeleton
// shimmer, and hold_button. Every multi-frame case builds from one call site,
// because mk() hashes the source location and a widget written on two lines
// is two entities.

#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
struct MotionFlags {
  ~MotionFlags() {
    motion::set_reduced(false);
    motion::set_instant(false);
    motion::pause(false);
  }
};
float fill_width(ImmTestHarness &h) {
  auto f = h.painted_part("progress_fill");
  return f ? f->rect.width : 0.f;
}
ComponentConfig bar_cfg() {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(400), pixels(24)})
      .with_debug_name("pb");
}
} // namespace

TEST(progress_without_motion_jumps_exactly) {
  MotionFlags flags;
  ImmTestHarness h;
  h.context().dt = 0.016f;
  float v = 0.25f;
  auto frame = [&] {
    return progress_bar(h.context(), mk(h.root(), 0), v, bar_cfg());
  };
  frame();
  h.layout_only();
  CHECK_APPROX(fill_width(h), 100.f);
  h.begin_frame();
  v = 0.75f;
  frame();
  h.layout_only();
  CHECK_APPROX(fill_width(h), 300.f);
}

TEST(progress_bar_tweens_and_lands) {
  MotionFlags flags;
  ImmTestHarness h;
  float v = 0.25f;
  auto frame = [&] {
    return progress_bar(h.context(), mk(h.root(), 0), v,
                        bar_cfg().with_value_motion(0.3f));
  };
  h.context().dt = 0.016f;
  auto first = frame();
  h.layout_only();
  CHECK_APPROX(fill_width(h), 100.f); // first sighting snaps
  CHECK_APPROX(first.as<float>(), 0.25f);

  v = 0.75f;
  h.context().dt = 0.05f;
  h.begin_frame();
  auto mid = frame();
  h.layout_only();
  const float mid_w = fill_width(h);
  CHECK(mid_w > 110.f && mid_w < 290.f);
  CHECK_APPROX(mid.as<float>(), 0.75f); // caller value, not the tween

  // Retargeting mid-flight starts from where the fill is.
  v = 0.5f;
  h.begin_frame();
  frame();
  h.layout_only();
  CHECK(fill_width(h) > 100.f && fill_width(h) < 300.f);
  for (int i = 0; i < 10; i++) {
    h.begin_frame();
    frame();
    h.layout_only();
  }
  CHECK_APPROX(fill_width(h), 200.f);
}

TEST(progress_reduced_motion_lands) {
  MotionFlags flags;
  ImmTestHarness h;
  float v = 0.25f;
  auto frame = [&] {
    return progress_bar(h.context(), mk(h.root(), 0), v,
                        bar_cfg().with_value_motion(0.3f));
  };
  frame();
  h.layout_only();
  motion::set_reduced(true);
  v = 0.75f;
  h.context().dt = 0.016f;
  h.begin_frame();
  frame();
  h.layout_only();
  CHECK_APPROX(fill_width(h), 300.f);
}

TEST(progress_indeterminate_bar_and_ring) {
  MotionFlags flags;
  ImmTestHarness h;
  h.context().dt = 0.05f;
  auto frame = [&] {
    progress_bar(h.context(), mk(h.root(), 0), 0.9f,
                 bar_cfg().with_indeterminate(1.0f));
    return circular_progress(
        h.context(), mk(h.root(), 1), 0.9f,
        ComponentConfig{}
            .with_size(ComponentSize{pixels(80), pixels(80)})
            .with_indeterminate(1.0f));
  };
  EntityID ring = -1;
  float x1 = 0, x2 = 0;
  for (int i = 0; i < 6; i++) {
    if (i) h.begin_frame();
    ring = frame().ent().id;
    h.layout_only();
    if (i == 2) x1 = h.painted_part("progress_fill")->rect.x;
    if (i == 5) x2 = h.painted_part("progress_fill")->rect.x;
  }
  CHECK(x2 > x1 + 20.f); // the segment travelled
  CHECK(h.find("progress_label") == nullptr);
  auto &st = UICollectionHolder::getEntityForID(ring)
                 ->get<HasCircularProgressState>();
  CHECK_APPROX(st.value, 0.25f);
  CHECK(st.start_angle.value > -80.f); // turned away from the top
}

TEST(circular_progress_tweens) {
  MotionFlags flags;
  ImmTestHarness h;
  float v = 0.f;
  auto frame = [&] {
    return circular_progress(h.context(), mk(h.root(), 0), v,
                             ComponentConfig{}
                                 .with_size(ComponentSize{pixels(80), pixels(80)})
                                 .with_value_motion(0.3f));
  };
  auto &st = frame().ent().get<HasCircularProgressState>();
  h.context().dt = 0.05f;
  v = 1.f;
  h.begin_frame();
  frame();
  CHECK(st.value > 0.05f && st.value < 0.95f);
  for (int i = 0; i < 10; i++) {
    h.begin_frame();
    frame();
  }
  CHECK_APPROX(st.value, 1.f);
}

TEST(skeleton_shimmer_moves_and_reduced_drops_it) {
  MotionFlags flags;
  ImmTestHarness h;
  h.context().dt = 0.05f;
  auto frame = [&] {
    return skeleton(h.context(), mk(h.root(), 0),
                    ComponentConfig{}.with_size(
                        ComponentSize{pixels(300), pixels(20)}));
  };
  float x1 = 0, x2 = 0;
  EntityID block = -1;
  for (int i = 0; i < 6; i++) {
    if (i) h.begin_frame();
    block = frame().ent().id;
    h.layout_only();
    if (i == 1) x1 = h.find("skeleton_shimmer")->rect().x;
    if (i == 5) x2 = h.find("skeleton_shimmer")->rect().x;
  }
  CHECK(x2 > x1 + 20.f);
  motion::set_reduced(true);
  h.begin_frame();
  frame();
  h.layout_only();
  CHECK(UICollectionHolder::getEntityForID(block)
            ->get<UIComponent>()
            .children.empty());
}

TEST(hold_button_fills_fires_once_and_drains) {
  MotionFlags flags;
  ImmTestHarness h;
  h.context().dt = 0.05f;
  auto frame = [&] {
    return hold_button(h.context(), mk(h.root(), 0), 0.3f,
                       ComponentConfig{}
                           .with_size(ComponentSize{pixels(200), pixels(40)})
                           .with_label("Hold to delete"));
  };
  auto btn = frame();
  h.layout_only();
  h.context().prev_active_id = btn.ent().id;
  h.context().mouse.pos = {100.f, 20.f};
  h.context().mouse.left_down = true;

  int fired = 0;
  float mid = 0;
  for (int i = 0; i < 10; i++) {
    h.begin_frame();
    auto r = frame();
    h.layout_only();
    if (r) fired++;
    if (i == 2) mid = r.as<float>();
  }
  CHECK(mid > 0.2f && mid < 0.8f);
  CHECK(fired == 1);
  UIComponent *fill = h.find("hold_fill");
  CHECK(fill != nullptr);
  if (fill) CHECK_APPROX(fill->rect().width, 200.f);

  h.context().mouse.left_down = false;
  for (int i = 0; i < 6; i++) {
    h.begin_frame();
    auto r = frame();
    h.layout_only();
    CHECK(!r);
    if (i == 5) CHECK_APPROX(r.as<float>(), 0.f);
  }
}

TEST(hold_button_cancels_off_the_button_and_takes_the_keyboard) {
  MotionFlags flags;
  ImmTestHarness h;
  h.context().dt = 0.05f;
  auto frame = [&] {
    return hold_button(h.context(), mk(h.root(), 0), 0.3f,
                       ComponentConfig{}
                           .with_size(ComponentSize{pixels(200), pixels(40)})
                           .with_label("Hold"));
  };
  auto btn = frame();
  h.layout_only();
  h.context().prev_active_id = btn.ent().id;
  h.context().mouse.pos = {100.f, 20.f};
  h.context().mouse.left_down = true;
  for (int i = 0; i < 3; i++) {
    h.begin_frame();
    frame();
    h.layout_only();
  }
  // Slide off while still down: the press is still active, the hold is not.
  h.context().mouse.pos = {500.f, 300.f};
  float after = 1.f;
  for (int i = 0; i < 6; i++) {
    h.begin_frame();
    after = frame().as<float>();
    h.layout_only();
  }
  CHECK_APPROX(after, 0.f);

  // Reduced motion must not land the timer early, and the keyboard holds it.
  motion::set_reduced(true);
  h.context().mouse.left_down = false;
  h.context().set_focus(btn.ent().id);
  int fired = 0;
  for (int i = 0; i < 10; i++) {
    h.begin_frame();
    h.context().all_actions[magic_enum::enum_index(
                                 ui_test::TestInputAction::WidgetPress)
                                 .value()] = true;
    auto r = frame();
    h.layout_only();
    if (i == 0) CHECK(r.as<float>() < 0.5f);
    if (r) fired++;
  }
  CHECK(fired == 1);
}

int main() { return ui_test::run_registered_tests("progress motion"); }
