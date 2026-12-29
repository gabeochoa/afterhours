// text_state_switch_test.cpp
// Hanabi #67: multi-line was a different widget over a different component,
// so growing a composer from one line to several rewrote every integration
// point that touched the field's state. These draw one entity with
// text_field in one shape, then the other, then back, and pin what has to
// survive -- and the three things that must not: the single-line length cap,
// single-line paste, and the other widget's pointer listeners.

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

ComponentConfig one_row() {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(400), pixels(44)})
      .with_font(UIComponent::DEFAULT_FONT, FONT)
      .with_debug_name("composer");
}
ComponentConfig many_rows() {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(400), pixels(160)})
      .with_font(UIComponent::DEFAULT_FONT, FONT)
      .with_line_height(pixels(LINE_H))
      .with_debug_name("composer");
}

// One field, drawn by whichever widget the caller says, two frames each
// because both size parts of themselves from the previous frame.
struct Composer {
  ImmTestHarness h;
  std::string text;
  Entity *entity = nullptr;

  explicit Composer(std::string initial) : text(std::move(initial)) {}

  void draw(bool multiline, int frames = 2) {
    for (int i = 0; i < frames; i++) {
      h.begin_frame();
      // One call site, which is the point: a branch between the two widget
      // names would be two imm entities and two fields.
      auto r = text_field(h.context(), mk(h.root(), 0), text,
                          (multiline ? many_rows() : one_row())
                              .with_multiline(multiline));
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
  // Reached through either spelling, it is the same object.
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

  // And back, line breaks and all: a single-line field clips them, it does
  // not edit the draft away.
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

  // Shrinking back restores the cap without truncating what is already there.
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
  // AnyTextAreaState is true of this state in both shapes now, so a
  // compile-time answer would paste lines into one row.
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
  // Two characters into the third row.
  c.h.context().mouse.pos =
      Vector2Type{fr.x + cmp->computed_padd[Axis::left] + 20.f,
                  fr.y + cmp->computed_padd[Axis::top] + LINE_H * 2.f + 5.f};
  field->get<HasClickListener>().cb(*field);
  CHECK(c.state().cursor_position == 12); // "aaaa\nbbbb\ncc"

  // The drag listener text_area installed is still on the entity when the
  // field is one row again, and must keep its hands off.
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

  // text_input selects everything on a focus it just gained. This field did
  // not just gain one, so the selection the person made is still theirs.
  c.draw(false);
  CHECK(c.state().is_focused);
  CHECK(c.state().selected_text() == "quick");
  c.draw(true);
  CHECK(c.state().is_focused);
  CHECK(c.state().selected_text() == "quick");
}

TEST(escape_still_belongs_to_whoever_encloses_a_text_area) {
  // Modal asks the state whether Escape blurs before closing itself. One
  // state for both widgets would have a text area answer yes -- the default
  // -- and swallow the press for good, since nothing in it blurs.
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

  // #556's storage, in the state it was made for: a document read in pieces,
  // with the line index over it.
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
