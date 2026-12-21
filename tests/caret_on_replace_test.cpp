// caret_on_replace_test.cpp -- hanabi #615: a host that rebinds a draft into
// an empty field needs the caret at its end, and a host that normalizes every
// frame needs it left alone.
//
// Upstream 2f224a87 made `replace_text_externally` keep the caret, which was
// right for uppercase/digits-only fields and wrong for Hanabi's composer. The
// composer binds replyDraft every frame and thirteen places write it from the
// host side, so a field created empty and seeded with "mine" kept its caret
// at 0 and the next keystrokes landed in front: typing " again" read
// " againmine". Hanabi worked around it by comparing strings and moving the
// caret before the widget ran, one frame behind the library's own compare.
//
// The seeded cases below type after the replacement rather than only reading
// cursor_position. The caret number is the mechanism; the text the user ends
// up with is the bug.
#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/text_input/component.h>
#include <afterhours/src/plugins/ui/text_input/text_area.h>

#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

struct Field {
  ImmTestHarness h;
  std::string text;
  Entity *outer = nullptr;
  CaretOnReplace placement = CaretOnReplace::Keep;
  bool set_placement = false;

  void build() {
    h.begin_frame();
    auto config = ComponentConfig{}.with_size({pixels(320), pixels(44)});
    if (set_placement)
      config.with_caret_on_replace(placement);
    auto r = imm::text_input(h.context(), mk(h.root(), 0), text, config);
    outer = &r.ent();
    h.layout_only();
  }
  text_input::HasTextInputState &state() {
    return outer->get<text_input::HasTextInputState>();
  }
  // The widget's own insert path, so this types where a keystroke would.
  void type(const std::string &keys) {
    for (char c : keys)
      text_input::insert_char(state(), static_cast<unsigned char>(c));
    text = state().text();
  }
};

struct Area {
  ImmTestHarness h;
  std::string text;
  Entity *outer = nullptr;
  CaretOnReplace placement = CaretOnReplace::Keep;
  bool set_placement = false;

  void build() {
    h.begin_frame();
    auto config = ComponentConfig{}.with_size({pixels(320), pixels(120)});
    if (set_placement)
      config.with_caret_on_replace(placement);
    auto r = text_input::text_area(h.context(), mk(h.root(), 0), text, config);
    outer = &r.ent();
    h.layout_only();
  }
  text_input::HasTextAreaState &state() {
    return outer->get<text_input::HasTextAreaState>();
  }
  void type(const std::string &keys) {
    for (char c : keys)
      text_input::insert_char(state(), static_cast<unsigned char>(c));
    text = state().text();
  }
};

} // namespace

TEST(a_host_seeded_empty_field_continues_at_the_end) {
  // The entry's own fixture, in the widget Hanabi's composer uses.
  Area a;
  a.set_placement = true;
  a.placement = CaretOnReplace::End;
  a.build(); // created empty, so the caret is 0
  CHECK(a.state().cursor_position == 0);

  a.text = "mine"; // the host rebinds the draft
  a.build();
  CHECK(a.state().text() == "mine");
  CHECK(a.state().cursor_position == 4);
  a.type(" again");
  CHECK(a.text == "mine again"); // not " againmine"
}

TEST(the_default_still_keeps_the_caret_where_it_was) {
  // Same fixture without the opt-in. This pins the old behaviour on purpose:
  // normalization fields depend on it, and #615 asked for a choice rather
  // than a reversal.
  Area a;
  a.build();
  a.text = "mine";
  a.build();
  CHECK(a.state().cursor_position == 0);
  a.type(" again");
  CHECK(a.text == " againmine");
}

TEST(per_frame_normalization_does_not_yank_the_caret) {
  Field f;
  f.text = "abc";
  f.build();
  f.state().cursor_position = 1;
  // The host uppercases what the user is in the middle of, every frame.
  f.text = "ABC";
  f.build();
  CHECK(f.state().cursor_position == 1);
  f.type("x");
  CHECK(f.text == "AxBC");
  f.text = "AXBC";
  f.build();
  CHECK(f.state().cursor_position == 2);
}

TEST(a_single_line_field_takes_the_same_choice) {
  Field f;
  f.set_placement = true;
  f.placement = CaretOnReplace::End;
  f.build();
  f.text = "search terms";
  f.build();
  CHECK(f.state().cursor_position == f.text.size());
  f.type("!");
  CHECK(f.text == "search terms!");
}

TEST(end_placement_measures_the_sanitized_text) {
  // Invalid UTF-8 becomes U+FFFD on the way in, which is longer than the byte
  // it replaced. The caret has to land at the end of what's stored, not at
  // the end of what the host handed over.
  Field f;
  f.set_placement = true;
  f.placement = CaretOnReplace::End;
  f.build();
  f.text = std::string("hi") + '\xFF';
  f.build();
  CHECK(f.state().cursor_position == f.state().text_size());
  CHECK(f.state().text_size() > 3);
  CHECK(f.text == f.state().text());
}

TEST(a_replacement_still_drops_the_selection_and_the_history) {
  Area a;
  a.set_placement = true;
  a.placement = CaretOnReplace::End;
  a.text = "one\ntwo";
  a.build();
  a.state().push_undo_snapshot();
  a.state().selection_anchor = 0;
  a.state().preferred_column = 7;

  a.text = "a different\ndraft entirely";
  a.build();
  CHECK(a.state().cursor_position == a.text.size());
  CHECK(!a.state().selection_anchor.has_value());
  CHECK(a.state().undo_stack.empty());
  CHECK(!a.state().undo()); // undo must not resurrect the replaced draft
  CHECK(a.text == "a different\ndraft entirely");
  CHECK(a.state().line_count() == 2);
  CHECK(a.state().preferred_column == 0);
}

TEST(the_choice_is_per_field_and_read_each_frame) {
  // A composer wants End while it's being seeded and Keep once the user owns
  // it, so the config isn't captured at creation.
  Field f;
  f.set_placement = true;
  f.placement = CaretOnReplace::End;
  f.build();
  f.text = "seeded";
  f.build();
  CHECK(f.state().cursor_position == 6);

  f.placement = CaretOnReplace::Keep;
  f.state().cursor_position = 2;
  f.text = "SEEDED";
  f.build();
  CHECK(f.state().cursor_position == 2);
}

TEST(an_unchanged_string_is_not_a_replacement) {
  // End placement must not drag the caret every frame. Only a host rewrite
  // counts, which is what makes this safe to leave on.
  Area a;
  a.set_placement = true;
  a.placement = CaretOnReplace::End;
  a.text = "mine";
  a.build();
  a.state().cursor_position = 1;
  a.build();
  a.build();
  CHECK(a.state().cursor_position == 1);
}

TEST(the_config_choice_survives_a_merge) {
  // apply_overrides forwards a hand-written list, and a field missing from it
  // is dropped without a sound. Styling defaults go through here.
  auto defaults = ComponentConfig{}.with_size({pixels(200), pixels(40)});
  auto merged = defaults.apply_overrides(
      ComponentConfig{}.with_caret_on_replace(CaretOnReplace::End));
  CHECK(merged.text_caret_on_replace == CaretOnReplace::End);
  // And an override that never mentions it leaves the default alone.
  auto quiet = defaults.apply_overrides(ComponentConfig{});
  CHECK(quiet.text_caret_on_replace == CaretOnReplace::Keep);
}

TEST(the_helper_takes_the_placement_directly) {
  // Hand-drawn fields call replace_text_externally themselves.
  text_input::HasTextInputState s;
  text_input::replace_text_externally(s, "mine",
                                      text_input::CaretPlacement::End);
  CHECK(s.cursor_position == 4);
  s.cursor_position = 1;
  text_input::replace_text_externally(s, "MINE");
  CHECK(s.cursor_position == 1); // Keep is the default argument too
}

int main() { return ui_test::run_registered_tests("caret_on_replace"); }
