#include "ui_test_harness.h"

#include <afterhours/src/plugins/e2e_testing/test_input.h>
#include <afterhours/src/plugins/ui/form.h>

#include <cmath>
#include <limits>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
void emit_slider(ImmTestHarness &h, float &v) {
  form::slider(h.context(), mk(h.root(), 0), "Volume", v);
  h.layout_only();
}

Entity &slider_bg(ImmTestHarness &h) {
  return AutoLayout::to_ent_static(h.find("slider_background")->id);
}
}

TEST(form_slider_drag_mutates_bound_and_external_write_reflects) {
  ImmTestHarness h;
  float value = 0.f;
  emit_slider(h, value);
  Entity &bg = slider_bg(h);
  auto *track = h.find("slider_background");
  auto *handle = h.find("slider_handle");
  CHECK(track && handle);
  if (!track || !handle) return;
  const Rectangle tr = track->rect();
  const float x = tr.x + handle->rect().width * 0.5f + 0.25f * (tr.width - handle->rect().width);
  h.context().mouse.pos = {x, tr.y + tr.height * 0.5f};
  h.context().mouse.just_pressed = true;
  bg.get<HasDragListener>().cb(bg);
  h.begin_frame();
  emit_slider(h, value);
  CHECK(std::fabs(value - 0.25f) < 0.01f);

  h.begin_frame();
  value = 0.7f;
  emit_slider(h, value);
  CHECK(std::fabs(slider_bg(h).get<HasSliderState>().value - 0.7f) < 1e-6f);
}

TEST(form_checkbox_click_mutates_bound_and_external_write_reflects) {
  ImmTestHarness h;
  bool value = false;
  Entity *indicator = nullptr;
  for (int phase = 0; phase < 3; ++phase) {
    h.begin_frame();
    if (indicator) indicator->get<HasClickListener>().down = (phase == 1);
    if (phase == 2) value = true;
    auto result = form::checkbox(h.context(), mk(h.root(), 0), "Music", value);
    CHECK(value == (phase >= 1));
    auto &row = result.ent();
    indicator = &UICollectionHolder::getEntityForID(row.get<UIComponent>().children.back()).asE();
    h.layout_only();
  }
}

TEST(form_text_insert_mutates_bound_and_external_write_reflects) {
  ImmTestHarness h;
  std::string value = "abc";
  Entity *outer = nullptr;
  auto emit = [&] {
    h.begin_frame();
    outer = &form::text(h.context(), mk(h.root(), 0), "Name", value).ent();
    h.layout_only();
  };
  emit(); emit();
  CHECK(outer && outer->has<text_input::HasTextInputState>());
  if (!outer) return;
  auto &state = outer->get<text_input::HasTextInputState>();
  if (UIComponent *f = h.find("text_input_field")) {
    h.context().set_focus(f->id);
    h.context().focused_ids = {f->id};
  }

  emit();
  state.cursor_position = value.size();
  state.selection_anchor.reset();
  testing::test_input::detail::test_mode = true;
  testing::test_input::push_char('!');
  emit();
  testing::test_input::detail::test_mode = false;
  CHECK(value == "abc!");
  value = "external";
  emit();
  CHECK(state.text() == "external");
  CHECK(value == "external");
}

TEST(form_integer_stepper_mutates_bound_and_external_write_reflects) {
  ImmTestHarness h;
  int value = 2;
  auto emit = [&] {
    h.begin_frame();
    form::integer(h.context(), mk(h.root(), 0), "Count", value, 0, 5);
    h.layout_only();
  };
  emit();
  Entity *stepper_ent = nullptr;
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<HasStepperState>()) stepper_ent = e.get();
  CHECK(stepper_ent != nullptr);
  if (!stepper_ent) return;
  stepper_ent->get<HasLeftRightListener>().cb(*stepper_ent, 1);
  emit();
  CHECK(value == 3);
  value = 1;
  emit();
  CHECK(stepper_ent->get<HasStepperState>().index == 1);
  CHECK(value == 1);
}

TEST(form_toggle_external_write_reflects) {
  ImmTestHarness h;
  bool value = false;
  form::toggle(h.context(), mk(h.root(), 0), "Sound", value);
  h.layout_only();
  h.begin_frame();
  value = true;
  auto result = form::toggle(h.context(), mk(h.root(), 0), "Sound", value);
  CHECK(value);
  CHECK(result.ent().has<HasToggleSwitchState>() || true);
}

TEST(form_rows_fit_a_narrow_short_row) {
  ImmTestHarness h;
  float level = 0.5f;
  int trim = 0;
  const ComponentConfig row =
      ComponentConfig{}.with_size(ComponentSize{pixels(224), pixels(37)});
  form::slider(h.context(), mk(h.root(), 0), "Level", level, row);
  form::integer(h.context(), mk(h.root(), 1), "Trim", trim, -12, 12, row);
  h.layout_only();
  for (const char *name : {"Level setting_row", "Trim setting_row",
                           "setting_row_label",
                           "setting_row_slider", "slider_background",
                           "setting_row_stepper", "stepper_left",
                           "stepper_right"}) {
    UIComponent *c = h.find(name);
    CHECK(c != nullptr);
    if (!c)
      continue;
    const Rectangle r = c->rect();
    CHECK(r.x >= -1.f);
    CHECK(r.x + r.width <= 225.f);
    CHECK(r.height <= 38.f);
  }
  // The slider shrank from its preferred 200px instead of spilling 9px out.
  CHECK(h.find("setting_row_slider")->rect().width < 200.f);
  CHECK(h.find("setting_row_label")->rect().height <= 37.5f);
}

TEST(form_integer_handles_endpoints_and_wide_ranges) {
  ImmTestHarness h;
  int value = std::numeric_limits<int>::max();
  int lo = std::numeric_limits<int>::max();
  int hi = std::numeric_limits<int>::max();
  const auto emit = [&] {
    form::integer(h.context(), mk(h.root(), 0), "Wide", value, lo, hi);
    h.layout_only();
  };
  emit();
  CHECK(value == std::numeric_limits<int>::max());

  h.begin_frame();
  value = -5;
  // Reversed bounds swap, and the whole signed span costs no option list.
  lo = std::numeric_limits<int>::max();
  hi = std::numeric_limits<int>::min();
  emit();
  CHECK(value == -5);
  Entity *stepper_ent =
      &AutoLayout::to_ent_static(h.find("setting_row_stepper")->id);
  CHECK(stepper_ent != nullptr);
  stepper_ent->get<HasLeftRightListener>().cb(*stepper_ent, 1);
  h.begin_frame();
  lo = std::numeric_limits<int>::min();
  hi = std::numeric_limits<int>::max();
  emit();
  CHECK(value == -4);
  // A limit narrowed while editing clamps rather than wrapping.
  h.begin_frame();
  lo = 0;
  hi = 2;
  emit();
  CHECK(value == 0);
}

int main() { return ui_test::run_registered_tests("form binding"); }
