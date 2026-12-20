// Text input reads the app clock, not graphics.h.
//
// That is what lets this TU build on the recording backend at all: a field
// used to include the graphics bodies for one get_time() call in the
// multi-click check, and graphics.h #errors without a window backend. The
// PSX variant includes this file unchanged.
//
// The manual reading is the assertion, not a convenience. Two clicks ten
// seconds apart are two clicks, and the next click a tenth of a second
// later is a double click, whatever the machine was doing in between.

#include "ui_test_harness.h"

#include <afterhours/src/clock.h>
#include <afterhours/src/plugins/ui/text_input/text_input.h>

#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace ti = afterhours::text_input;

namespace {
constexpr float CHAR_W = 10.f; // 20px font, harness measure stub

Entity *entity_named(const char *name) {
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return e.get();
  }
  return nullptr;
}
} // namespace

TEST(the_clock_can_be_held_still_and_handed_back) {
  clock::set_manual_time(12.5);
  CHECK_APPROX(static_cast<float>(clock::now()), 12.5f);
  clock::set_manual_time(12.6);
  CHECK_APPROX(static_cast<float>(clock::now()), 12.6f);
  clock::clear_manual_time();
  const double first = clock::now();
  CHECK(clock::now() >= first);
}

TEST(a_text_area_double_click_follows_the_app_clock) {
  ImmTestHarness h;
  std::string text = "alpha beta gamma";
  Entity *area = nullptr;
  auto emit = [&] {
    auto r = text_area(
        h.context(), mk(h.root(), 0), text,
        ComponentConfig{}
            .with_size(ComponentSize{pixels(400), pixels(200)})
            .with_font(UIComponent::DEFAULT_FONT, 20.f)
            .with_line_height(pixels(20)));
    area = &r.ent();
  };
  for (int i = 0; i < 3; i++) {
    h.begin_frame();
    emit();
    h.layout_only();
  }

  UIComponent *field = h.find("text_area_field");
  Entity *field_ent = entity_named("text_area_field");
  ui_test::check(field != nullptr && field_ent != nullptr && area != nullptr,
                 "the field exists", __FILE__, __LINE__);
  if (!field || !field_ent || !area)
    return;
  h.context().focus_id = field->id;
  const RectangleType rect = field->rect();
  // Byte 8 is inside "beta", which spans [6, 10).
  h.context().mouse.pos = Vector2Type{
      rect.x + field->computed_padd[Axis::left] + 8.f * CHAR_W,
      rect.y + field->computed_padd[Axis::top] + 5.f};
  h.context().mouse.left_down = true;
  h.context().mouse.press_moved = false;

  auto &state = area->get<ti::HasTextAreaState>();
  const auto click = [&] {
    field_ent->get<HasClickListener>().cb(*field_ent);
    if (field_ent->has<HasDragListener>())
      field_ent->get<HasDragListener>().cb(*field_ent);
  };

  clock::set_manual_time(100.0);
  click();
  CHECK(!state.has_selection());
  CHECK(state.cursor_position == 8);

  // Ten seconds later is a new first click, not a double.
  clock::set_manual_time(110.0);
  click();
  CHECK(!state.has_selection());
  CHECK(state.click_count == 1);

  // A tenth of a second after that selects the word.
  clock::set_manual_time(110.1);
  click();
  CHECK(state.selected_text() == "beta");

  clock::clear_manual_time();
  h.context().mouse.left_down = false;
}

TEST(a_single_line_field_lays_out_without_a_window_backend) {
  ImmTestHarness h;
  std::string text = "hello";
  for (int i = 0; i < 2; i++) {
    h.begin_frame();
    imm::text_input(h.context(), mk(h.root(), 0), text,
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(220), pixels(40)})
                        .with_font(UIComponent::DEFAULT_FONT, 14.f));
    h.layout_only();
  }
  UIComponent *field = h.find("text_input_field");
  ui_test::check(field != nullptr, "the field exists", __FILE__, __LINE__);
  if (field)
    CHECK(field->rect().width > 0.f);
  CHECK(text == "hello");
}

int main() { return ui_test::run_registered_tests("text_input_clock"); }
