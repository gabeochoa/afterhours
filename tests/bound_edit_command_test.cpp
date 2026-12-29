// bound_edit_command_test.cpp -- hanabi #565: an edit sent from outside the
// UI has to survive the widget's next frame.
//
// The verbs were already here. The seam was not: `apply_edit_command(state,
// cmd)` mutates state alone, so the widget's init sees `s.text() != text`,
// reads it as a host replacement, restores the bound string and clears the
// undo stack. A native Edit menu paste therefore appeared to work and was
// gone a frame later, which is why Hanabi grew an ordered per-entity batch
// that each of its four text call sites had to apply by hand.
//
// Every case here that involves a widget builds the real widget again after
// the edit. Asserting on the state right after the command is exactly the
// check that let the bug ship.
#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/text_input/component.h>
#include <afterhours/src/plugins/ui/text_input/text_area.h>

#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using text_input::EditCommand;
using ui_test::ImmTestHarness;

namespace {

Entity *find_by_name(const char *name) {
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return e.get();
  return nullptr;
}

// End one library frame and open the next, the way end_frame() plus the next
// reader do. The harness's begin_frame() only clears children, so without
// this the frame clock never moves and nothing could ever expire.
void advance_frame() {
  mouse_edges::close_frame();
  (void)mouse_edges::frame();
}

// One single-line field rebuilt by hand, so a case can leave it unbuilt for a
// frame and mean it.
struct Field {
  ImmTestHarness h;
  std::string text;
  Entity *outer = nullptr;
  bool changed = false;
  bool disabled = false;
  bool readonly = false;

  explicit Field(std::string initial) : text(std::move(initial)) {}

  void build() {
    h.begin_frame();
    auto r = imm::text_input(h.context(), mk(h.root(), 0), text,
                             ComponentConfig{}
                                 .with_size({pixels(320), pixels(44)})
                                 .with_disabled(disabled)
                                 .with_readonly(readonly));
    outer = &r.ent();
    changed = static_cast<bool>(r);
    h.layout_only();
  }
  text_input::HasTextInputState &state() {
    return outer->get<text_input::HasTextInputState>();
  }
};

struct Area {
  ImmTestHarness h;
  std::string text;
  Entity *outer = nullptr;
  bool changed = false;

  explicit Area(std::string initial) : text(std::move(initial)) {}

  void build() {
    h.begin_frame();
    auto r = text_input::text_area(
        h.context(), mk(h.root(), 0), text,
        ComponentConfig{}.with_size({pixels(320), pixels(120)}));
    outer = &r.ent();
    changed = static_cast<bool>(r);
    h.layout_only();
  }
  text_input::HasTextAreaState &state() {
    return outer->get<text_input::HasTextAreaState>();
  }
};

} // namespace

TEST(bound_edit_changes_the_string_and_keeps_earlier_undo_history) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  Field f("hello");
  f.build();

  // An earlier edit, so the history at risk is not only the one the paste
  // itself pushes.
  CHECK(text_input::apply_edit_command(f.state(), f.text,
                                       EditCommand::DeleteBack));
  CHECK(f.text == "hell");
  f.build(); // the frame that used to restore "hello" and clear the stack
  CHECK(f.text == "hell");
  CHECK(f.state().undo_stack.size() == 1);

  clipboard::set_text("p!");
  CHECK(text_input::apply_edit_command(f.state(), f.text, EditCommand::Paste));
  CHECK(f.text == "hellp!");
  f.build();
  CHECK(f.text == "hellp!");
  CHECK(f.state().undo_stack.size() == 2);

  CHECK(text_input::apply_edit_command(f.state(), f.text, EditCommand::Undo));
  CHECK(f.text == "hell");
  CHECK(text_input::apply_edit_command(f.state(), f.text, EditCommand::Undo));
  CHECK(f.text == "hello"); // all the way back through the earlier edit
  f.build();
  CHECK(f.text == "hello");
}

TEST(menu_paste_by_focus_id_lands_in_the_bound_string) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  Field f("hello");
  f.build();
  f.build();
  Entity *inner = find_by_name("text_input_field");
  CHECK(inner != nullptr);
  if (!inner) return;
  f.h.context().set_focus(inner->id);

  // What a native Edit menu has: an id and a verb. Focus sits on the inner
  // field while the state lives on the outer entity, so this also pins that
  // the queue walks up rather than filing the paste where nobody reads it.
  clipboard::set_text(" world");
  CHECK(text_input::queue_edit_command(f.h.context().focus_id,
                                       EditCommand::Paste));
  advance_frame();
  f.build();
  CHECK(f.text == "hello world");
  CHECK(f.changed); // the widget reports it, so an app can save the draft

  // Undo from the menu too, and the history it needs is still there.
  CHECK(text_input::queue_edit_command(f.h.context().focus_id,
                                       EditCommand::Undo));
  f.build();
  CHECK(f.text == "hello");
  CHECK(text_input::queue_edit_command(f.h.context().focus_id,
                                       EditCommand::Redo));
  f.build();
  CHECK(f.text == "hello world");
}

TEST(queued_commands_run_in_order) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  clipboard::set_text("new");

  Field replaced("the whole old draft");
  replaced.build();
  CHECK(text_input::queue_edit_command(*replaced.outer, EditCommand::SelectAll));
  CHECK(text_input::queue_edit_command(*replaced.outer, EditCommand::Paste));
  replaced.build();
  CHECK(replaced.text == "new");
}

TEST(queued_order_is_the_callers_not_a_fixed_one) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  clipboard::set_text("new");

  // The same two verbs the other way round append, then select the lot.
  Field f("old ");
  f.build();
  CHECK(text_input::queue_edit_command(*f.outer, EditCommand::Paste));
  CHECK(text_input::queue_edit_command(*f.outer, EditCommand::SelectAll));
  f.build();
  CHECK(f.text == "old new");
  CHECK(f.state().has_selection());
  CHECK(f.state().selection_start() == 0);
  CHECK(f.state().selection_end() == f.text.size());
}

TEST(a_batch_queued_after_the_field_built_still_gets_the_next_frame) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  Field f("hello");
  f.build();
  clipboard::set_text("!");
  CHECK(text_input::queue_edit_command(*f.outer, EditCommand::Paste));
  advance_frame(); // the field had already built when the menu pick arrived
  f.build();
  CHECK(f.text == "hello!");
}

TEST(a_field_that_does_not_build_drops_its_batch) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  Field f("hello");
  f.build();
  clipboard::set_text(" leaked");
  CHECK(text_input::queue_edit_command(*f.outer, EditCommand::Paste));
  // A sheet took the screen: two frames pass with this field unbuilt.
  advance_frame();
  advance_frame();
  f.build();
  CHECK(f.text == "hello");
  CHECK(!f.changed);

  // Expired means dropped, not wedged -- the next menu pick works normally.
  clipboard::set_text("!");
  CHECK(text_input::queue_edit_command(*f.outer, EditCommand::Paste));
  f.build();
  CHECK(f.text == "hello!");
}

TEST(queued_cut_and_copy_see_the_selection) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  Field f("hello world");
  f.build();
  f.state().selection_anchor = 5;
  f.state().cursor_position = 11;
  CHECK(text_input::queue_edit_command(*f.outer, EditCommand::Copy));
  f.build();
  CHECK(clipboard::get_text() == " world");
  CHECK(f.text == "hello world"); // copy is not a mutation

  CHECK(text_input::queue_edit_command(*f.outer, EditCommand::Cut));
  f.build();
  CHECK(f.text == "hello");
  CHECK(clipboard::get_text() == " world");
}

TEST(a_disabled_field_drops_the_batch_rather_than_deferring_it) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  Field f("hello");
  f.build();
  clipboard::set_text("!");
  CHECK(text_input::queue_edit_command(*f.outer, EditCommand::Paste));
  f.disabled = true;
  f.build();
  CHECK(f.text == "hello");
  f.disabled = false;
  f.build();
  CHECK(f.text == "hello"); // not waiting around for the field to come back
}

TEST(a_readonly_field_refuses_the_mutation_but_not_the_selection) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  Field f("hello");
  f.build();
  clipboard::set_text("!");
  CHECK(text_input::queue_edit_command(*f.outer, EditCommand::Paste));
  CHECK(text_input::queue_edit_command(*f.outer, EditCommand::SelectAll));
  f.readonly = true; // this frame's config is what counts
  f.build();
  CHECK(f.text == "hello");
  CHECK(f.state().has_selection());
}

TEST(a_host_replacement_still_wins_before_the_batch_runs) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  Field f("hello");
  f.build();
  CHECK(text_input::apply_edit_command(f.state(), f.text,
                                       EditCommand::DeleteBack));
  f.build();
  CHECK(f.text == "hell");

  // The host rebound a different draft between frames, and a menu verb is
  // queued against it. The verb edits the draft the user can see.
  f.text = "hi";
  CHECK(text_input::queue_edit_command(*f.outer, EditCommand::DeleteBack));
  f.build();
  CHECK(f.text == "h");
  // Undo goes back to the draft, never to the text the host replaced.
  CHECK(text_input::queue_edit_command(*f.outer, EditCommand::Undo));
  f.build();
  CHECK(f.text == "hi");
}

TEST(the_queue_refuses_things_that_are_not_text_fields) {
  Field f("hello");
  f.build();
  CHECK(!text_input::queue_edit_command(f.h.root(), EditCommand::Paste));
  CHECK(!text_input::queue_edit_command(EntityID{-9999}, EditCommand::Paste));
  f.build();
  CHECK(f.text == "hello");
}

TEST(text_area_menu_paste_keeps_its_lines_and_its_history) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  Area a("one\ntwo");
  a.build();
  CHECK(a.state().line_count() == 2);

  CHECK(text_input::apply_edit_command(a.state(), a.text,
                                       EditCommand::DeleteBack));
  a.build();
  CHECK(a.text == "one\ntw");

  clipboard::set_text("o\nthree");
  CHECK(text_input::queue_edit_command(*a.outer, EditCommand::Paste));
  a.build();
  CHECK(a.text == "one\ntwo\nthree");
  CHECK(a.changed);
  CHECK(a.state().line_count() == 3); // the line index followed the paste
  CHECK(a.state().undo_stack.size() == 2);

  CHECK(text_input::queue_edit_command(*a.outer, EditCommand::Undo));
  a.build();
  CHECK(a.text == "one\ntw");
  CHECK(a.state().line_count() == 2);
  CHECK(text_input::queue_edit_command(*a.outer, EditCommand::Undo));
  a.build();
  CHECK(a.text == "one\ntwo");
}

TEST(text_area_queued_by_its_inner_field_id) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  Area a("draft");
  a.build();
  a.build();
  Entity *inner = find_by_name("text_area_field");
  CHECK(inner != nullptr);
  if (!inner) return;
  a.h.context().set_focus(inner->id);
  clipboard::set_text("!");
  CHECK(text_input::queue_edit_command(a.h.context().focus_id,
                                       EditCommand::Paste));
  a.build();
  CHECK(a.text == "draft!");
}

TEST(the_entity_dispatch_takes_a_bound_string_too) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  Field f("hello");
  f.build();
  clipboard::set_text("!");
  CHECK(text_input::apply_edit_command_to_entity(*f.outer, f.text,
                                                 EditCommand::Paste));
  CHECK(f.text == "hello!");
  f.build();
  CHECK(f.text == "hello!");
  // No text state, no edit, and the string is left alone.
  std::string other = "untouched";
  CHECK(!text_input::apply_edit_command_to_entity(f.h.root(), other,
                                                  EditCommand::Paste));
  CHECK(other == "untouched");
}

TEST(a_menu_undo_leaves_the_caret_visible) {
  clipboard::MemoryProvider memory;
  clipboard::ScopedProvider scope(memory);
  Field f("hello");
  f.build();
  CHECK(text_input::apply_edit_command(f.state(), f.text,
                                       EditCommand::DeleteBack));
  f.state().cursor_blink_timer = f.state().cursor_blink_rate * 1.5f;
  CHECK(text_input::queue_edit_command(*f.outer, EditCommand::Undo));
  f.build();
  CHECK(f.text == "hello");
  CHECK(f.state().cursor_blink_timer < f.state().cursor_blink_rate);
}

int main() { return ui_test::run_registered_tests("bound_edit_command"); }
