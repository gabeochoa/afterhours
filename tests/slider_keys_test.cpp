// slider_keys_test.cpp
// A focused slider answered the arrows and nothing else, so getting to the
// end of a track took fifty presses and Home did nothing at all. The full
// keyboard is opt-in behind with_slider_keys(), because the inventory item
// carried a default flip that belongs to a separate decision.
//
// State only, on purpose: the value is the whole claim, and a still of a
// knob at 60% can't say which key put it there. Keys go in through the
// injector the way raw_text_edit_test does it, and the arrows go through
// the real listener the input system calls.

#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"

#include <cmath>
#include <limits>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
struct Fixture {
  ImmTestHarness h;
  float value = 0.5f;
  ComponentConfig extra;
  bool changed = false;

  void frame() {
    h.begin_frame();
    auto cfg = ComponentConfig{}
                   .with_size(ComponentSize{pixels(300), pixels(36)})
                   .with_debug_name("sl")
                   .apply_overrides(extra);
    changed = bool(slider(h.context(), mk(h.root(), 0), value, cfg));
    h.layout_only();
  }
  Entity *bg() {
    UIComponent *c = h.find("slider_background");
    return c ? &AutoLayout::to_ent_static(c->id) : nullptr;
  }
  void focus() {
    if (Entity *b = bg())
      h.context().focus_id = b->id;
  }
  // One frame with `key` pressed, optionally with Shift held.
  void press(int key, bool shift = false) {
    testing::test_input::detail::test_mode = true;
    testing::input_injector::reset_all();
    if (shift)
      testing::input_injector::set_key_held(keys::LEFT_SHIFT);
    testing::input_injector::set_key_down(key);
    testing::input_injector::reset_frame();
    frame();
    testing::input_injector::reset_all();
    testing::test_input::detail::test_mode = false;
  }
  // The arrow listener, exactly as HandleLeftRight calls it.
  void arrow(int dir, bool shift = false) {
    testing::test_input::detail::test_mode = true;
    testing::input_injector::reset_all();
    if (shift)
      testing::input_injector::set_key_held(keys::LEFT_SHIFT);
    if (Entity *b = bg())
      b->get<HasLeftRightListener>().cb(*b, dir);
    testing::input_injector::reset_all();
    testing::test_input::detail::test_mode = false;
    frame(); // the pending change reaches the caller's value here
  }
};
bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }
} // namespace

TEST(home_and_end_are_the_ends_of_the_track) {
  Fixture f;
  f.extra.with_slider_keys();
  f.frame();
  f.focus();
  f.press(keys::HOME);
  CHECK(near(f.value, 0.f));
  CHECK(f.changed);
  f.press(keys::END);
  CHECK(near(f.value, 1.f));
  // A caller mapping the fraction onto 20..80 gets its own ends, which is
  // why Home isn't a literal value the library invents. There's no ranged
  // slider in the library to ask instead.
  f.press(keys::HOME);
  CHECK(near(20.f + f.value * 60.f, 20.f));
  f.press(keys::END);
  CHECK(near(20.f + f.value * 60.f, 80.f));
  // Pressing End again changes nothing and doesn't claim it did.
  f.press(keys::END);
  CHECK(!f.changed);
}

TEST(pages_and_shift_arrows_move_by_their_own_steps) {
  Fixture f;
  f.extra.with_slider_keys();
  f.frame();
  f.focus();
  f.press(keys::PAGE_UP);
  CHECK(near(f.value, 0.60f));
  f.press(keys::PAGE_DOWN);
  f.press(keys::PAGE_DOWN);
  CHECK(near(f.value, 0.40f));
  f.arrow(1); // the arrow step the slider always had
  CHECK(near(f.value, 0.41f));
  f.arrow(1, true); // ten of them
  CHECK(near(f.value, 0.51f));
  f.arrow(-1, true);
  CHECK(near(f.value, 0.41f));
}

TEST(a_custom_step_scales_shift_but_not_the_page) {
  Fixture f;
  f.extra.with_slider_keys(SliderKeys{.step = 0.002f, .page = 0.25f});
  f.frame();
  f.focus();
  f.arrow(1);
  CHECK(near(f.value, 0.502f));
  f.arrow(1, true);
  CHECK(near(f.value, 0.522f));
  f.press(keys::PAGE_UP);
  CHECK(near(f.value, 0.772f));
  // Pages clamp at the ends rather than wrapping or overshooting.
  f.press(keys::PAGE_UP);
  CHECK(near(f.value, 1.f));
  f.press(keys::PAGE_DOWN);
  f.press(keys::PAGE_DOWN);
  f.press(keys::PAGE_DOWN);
  f.press(keys::PAGE_DOWN);
  f.press(keys::PAGE_DOWN);
  CHECK(near(f.value, 0.f));
}

TEST(junk_steps_fall_back_instead_of_freezing_the_slider) {
  Fixture f;
  f.extra.with_slider_keys(SliderKeys{
      .step = std::numeric_limits<float>::quiet_NaN(), .page = -2.f});
  f.frame();
  f.focus();
  f.arrow(1);
  CHECK(near(f.value, 0.51f));
  f.press(keys::PAGE_UP);
  CHECK(near(f.value, 0.61f));
}

// The opt-in is the point: without it nothing here moves, including
// Shift+arrow, which still takes the single step it always took.
TEST(a_slider_nobody_asked_about_keeps_the_arrows_only) {
  Fixture f;
  f.frame();
  f.focus();
  for (int key : {keys::HOME, keys::END, keys::PAGE_UP, keys::PAGE_DOWN}) {
    f.press(key);
    CHECK(near(f.value, 0.5f));
  }
  f.arrow(1, true);
  CHECK(near(f.value, 0.51f));
}

TEST(only_the_focused_slider_answers) {
  Fixture f;
  f.extra.with_slider_keys();
  f.frame(); // never focused
  f.press(keys::END);
  CHECK(near(f.value, 0.5f));
  f.focus();
  f.h.context().add_input_gate("modal", [](EntityID) { return false; });
  f.press(keys::END);
  CHECK(near(f.value, 0.5f)); // a modal above it owns the keyboard
  f.h.context().remove_input_gate("modal");
  f.press(keys::END);
  CHECK(near(f.value, 1.f));
}

TEST(a_disabled_opted_in_slider_answers_nothing) {
  Fixture f;
  f.extra.with_slider_keys().with_disabled(true);
  f.frame();
  f.focus();
  f.press(keys::END);
  CHECK(near(f.value, 0.5f));
  f.arrow(1);
  CHECK(near(f.value, 0.5f));
}

// The listener used to be installed once, so it would have kept the first
// frame's step forever. Changing or withdrawing the config has to land.
TEST(the_step_follows_the_config_across_frames) {
  Fixture f;
  f.frame();
  f.focus();
  f.arrow(1, true);
  CHECK(near(f.value, 0.51f)); // not opted in yet
  f.extra.with_slider_keys(SliderKeys{.step = 0.05f});
  f.frame();
  f.arrow(1);
  CHECK(near(f.value, 0.56f));
  f.extra = ComponentConfig{};
  f.frame();
  f.arrow(1, true);
  CHECK(near(f.value, 0.57f)); // withdrawn again
  ComponentConfig merged;
  merged.apply_overrides_from(ComponentConfig{}.with_slider_keys());
  CHECK(merged.slider_keys.has_value());
}

int main() { return ui_test::run_registered_tests("slider keys"); }
