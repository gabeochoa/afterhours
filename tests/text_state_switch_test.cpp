#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/text_input/text_input.h>

#include <string>
#include <type_traits>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace ti = afterhours::text_input;

static_assert(std::is_same_v<ti::HasTextInputState, ti::HasTextAreaState>);
static_assert(
    std::is_same_v<ti::HasTextInputStateT<ti::GapBufferStorage>,
                   ti::HasTextAreaStateT<ti::GapBufferStorage>>);

namespace {
constexpr float FONT = 20.f; // the harness stub measures 10px a byte
constexpr float LINE_H = 20.f;

ComponentConfig config_for(bool multiline) {
  ComponentConfig c =
      ComponentConfig{}
          .with_size(
              ComponentSize{pixels(400), pixels(multiline ? 160 : 44)})
          .with_font(UIComponent::DEFAULT_FONT, FONT)
          .with_debug_name("composer")
          .with_multiline(multiline);
  if (multiline)
    c.with_line_height(pixels(LINE_H));
  return c;
}

struct Composer {
  ImmTestHarness h;
  std::string text;
  Entity *entity = nullptr;

  explicit Composer(std::string initial) : text(std::move(initial)) {}

  void draw(bool multiline, int frames = 2) {
    for (int i = 0; i < frames; i++) {
      h.begin_frame();
      auto r = text_field(h.context(), mk(h.root(), 0), text,
                          config_for(multiline));
      entity = &r.ent();
      h.layout_only();
    }
  }
  ti::HasTextInputState &state() {
    return entity->get<ti::HasTextInputState>();
  }
  Entity *field() {
    for (const auto &e : UICollectionHolder::get().collection.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          (e->get<UIComponentDebug>().name() == "text_area_field" ||
           e->get<UIComponentDebug>().name() == "text_input_field"))
        return e.get();
    return nullptr;
  }
};
} // namespace

TEST(one_entity_one_state_whichever_widget_drew_it) {
  Composer c("hello");
  c.draw(false);
  Entity *was = c.entity;
  CHECK(c.entity->has<ti::HasTextInputState>());
  CHECK(!c.state().multiline);
  c.draw(true);
  CHECK(c.entity == was);
  CHECK(c.entity->has<ti::HasTextAreaState>());
  CHECK(c.state().multiline);
  CHECK(&c.entity->get<ti::HasTextAreaState>() == &c.state());
  c.draw(false);
  CHECK(!c.state().multiline);
}

TEST(growing_a_composer_keeps_the_draft_caret_selection_and_undo) {
  Composer c("the quick brown fox");
  c.draw(false);
  auto &s = c.state();
  s.push_undo_snapshot();
  s.selection_anchor = 4;
  s.cursor_position = 9; // "quick"
  int submits = 0;
  c.entity->addComponentIfMissing<ti::HasTextInputListener>(
      nullptr, [&](Entity &) { submits++; });

  c.draw(true);
  CHECK(c.text == "the quick brown fox");
  CHECK(c.state().cursor_position == 9);
  CHECK(c.state().selected_text() == "quick");
  CHECK(c.state().undo_stack.size() == 1);
  CHECK(c.entity->has<ti::HasTextInputListener>());
  CHECK(submits == 0);

  c.text = "one\ntwo\nthree";
  c.draw(true);
  c.state().selection_anchor = 4;
  c.state().cursor_position = 7;
  c.draw(false);
  CHECK(c.text == "one\ntwo\nthree");
  CHECK(c.state().selected_text() == "two");
  c.draw(true);
  CHECK(c.state().line_count() == 3);
  CHECK(c.state().selected_text() == "two");
}

TEST(the_single_line_length_cap_does_not_follow_the_field_up) {
  Composer c(std::string(250, 'a'));
  c.draw(false);
  CHECK(c.state().max_length == 256);
  c.draw(true);
  CHECK(c.state().max_length == 0);
  ti::insert_pasted_text(c.state(), std::string(100, 'b'));
  CHECK(c.state().text_size() == 350);

  c.text = c.state().text();
  c.draw(false);
  CHECK(c.state().max_length == 256);
  CHECK(c.state().text_size() == 350);
  CHECK(!ti::insert_char(c.state(), 'c'));
}

TEST(a_cap_the_caller_set_survives_both_switches) {
  Composer c("hello");
  c.draw(false);
  c.state().max_length = 10;
  c.draw(true);
  CHECK(c.state().max_length == 10);
  c.draw(false);
  CHECK(c.state().max_length == 10);

  Composer unlimited("hello");
  unlimited.draw(false);
  unlimited.state().max_length = 0; // not the single-line default
  unlimited.draw(true);
  unlimited.draw(false);
  CHECK(unlimited.state().max_length == 0);
}

TEST(paste_asks_the_field_not_the_type) {
  Composer c("");
  c.draw(false);
  ti::insert_pasted_text(c.state(), "one\ntwo");
  CHECK(c.state().text() == "one two");

  c.text = c.state().text();
  c.draw(true);
  c.state().cursor_position = c.state().text_size();
  ti::insert_pasted_text(c.state(), "\nthree");
  CHECK(c.state().text() == "one two\nthree");

  c.text = c.state().text();
  c.draw(false);
  c.state().cursor_position = c.state().text_size();
  ti::insert_pasted_text(c.state(), "\nfour");
  CHECK(c.state().text() == "one two\nthree four");
}

TEST(clicking_after_a_switch_measures_rows_not_one_row) {
  Composer c("aaaa\nbbbb\ncccc");
  c.draw(false, 3);
  c.draw(true, 3);
  Entity *field = c.field();
  CHECK(field != nullptr && field->has<HasClickListener>());
  if (!field)
    return;
  auto *cmp = c.h.find("text_area_field");
  CHECK(cmp != nullptr);
  if (!cmp)
    return;
  const RectangleType fr = cmp->rect();
  c.h.context().mouse.pos =
      Vector2Type{fr.x + cmp->computed_padd[Axis::left] + 20.f,
                  fr.y + cmp->computed_padd[Axis::top] + LINE_H * 2.f + 5.f};
  field->get<HasClickListener>().cb(*field);
  CHECK(c.state().cursor_position == 12); // "aaaa\nbbbb\ncc"

  CHECK(field->has<HasDragListener>());
  c.draw(false, 3);
  const size_t caret = c.state().cursor_position;
  c.h.context().mouse.left_down = true;
  c.h.context().mouse.press_moved = true;
  c.h.context().mouse.pos = Vector2Type{fr.x, fr.y};
  field->get<HasDragListener>().cb(*field);
  CHECK(c.state().cursor_position == caret);
}

TEST(focus_and_selection_survive_the_switch) {
  Composer c("the quick brown fox");
  c.draw(true, 3);
  Entity *field = c.field();
  CHECK(field != nullptr);
  if (!field)
    return;
  c.h.context().focus_id = field->id;
  c.draw(true);
  CHECK(c.state().is_focused);
  c.state().selection_anchor = 4;
  c.state().cursor_position = 9;

  c.draw(false);
  CHECK(c.state().is_focused);
  CHECK(c.state().selected_text() == "quick");
  c.draw(true);
  CHECK(c.state().is_focused);
  CHECK(c.state().selected_text() == "quick");
}

TEST(escape_still_belongs_to_whoever_encloses_a_text_area) {
  Composer c("hello");
  c.draw(true);
  CHECK(!c.state().escape_blurs);
  CHECK(!c.state().masked);
  c.draw(false);
  CHECK(c.state().escape_blurs);
}

TEST(edit_commands_and_a_gap_buffer_take_the_same_road) {
  Composer c("one\ntwo");
  c.draw(true);
  c.state().selection_anchor = 0;
  c.state().cursor_position = c.state().text_size();
  CHECK(ti::apply_edit_command_to_entity(*c.entity, ti::EditCommand::Cut) ||
        c.state().text().empty());
  CHECK(c.state().text().empty());
  CHECK(c.state().line_count() == 1);

  ti::HasTextInputStateT<ti::GapBufferStorage> doc("alpha\nbeta\ngamma");
  doc.set_multiline(true);
  CHECK(doc.max_length == 0);
  CHECK(doc.line_count() == 3);
  doc.cursor_position = 8;
  CHECK(doc.cursor_position_rc().row == 1);
  ti::insert_pasted_text(doc, "\ndelta");
  doc.rebuild_line_index();
  CHECK(doc.line_count() == 4);
}

int main() { return ui_test::run_registered_tests("text state switch"); }
