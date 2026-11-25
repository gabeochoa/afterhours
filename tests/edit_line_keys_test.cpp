// edit_line_keys_test.cpp
// text_input::edit_line_from_keys and the parameterized
// edit_command_from_keys / update_raw_text_edit: a hand-drawn field runs the
// raw field's per-frame update -- default_keymap edit chords with exact
// modifiers, typed characters, cursor motion -- driven headlessly through
// fake LineEditKeys so no window is needed.

#define AFTERHOURS_NO_IMM_TEXT_INPUT

#include <cstdio>
#include <optional>
#include <queue>
#include <set>
#include <string>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/ui/text_input/raw_text_edit.h>

using namespace afterhours;
using namespace afterhours::text_input;
using ui::DefaultAction;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

struct FakeKeys {
  std::set<int> pressed;
  std::set<int> down;
  std::queue<int> chars;

  LineEditKeys make() {
    LineEditKeys keys;
    keys.is_pressed = [this](int key) { return pressed.count(key) > 0; };
    keys.is_down = [this](int key) { return down.count(key) > 0; };
    keys.get_char = [this]() {
      if (chars.empty())
        return 0;
      int cp = chars.front();
      chars.pop();
      return cp;
    };
    return keys;
  }

  void type(const std::string &text) {
    for (unsigned char c : text)
      chars.push(c);
  }

  // Hold exactly the chord's modifiers and press its key.
  void press(input::KeyChord chord) {
    using KC = input::KeyChord;
    pressed = {chord.key};
    down.clear();
    if (chord.required_modifiers & KC::MOD_SHIFT)
      down.insert(keys::LEFT_SHIFT);
    if (chord.required_modifiers & KC::MOD_CTRL)
      down.insert(keys::LEFT_CONTROL);
    if (chord.required_modifiers & KC::MOD_ALT)
      down.insert(keys::LEFT_ALT);
    if (chord.required_modifiers & KC::MOD_SUPER)
      down.insert(keys::LEFT_SUPER);
  }

  void press_action(DefaultAction action) {
    static const auto mapping = ui::default_keymap<DefaultAction>();
    press(std::get<input::KeyChord>(
        mapping.at(static_cast<int>(action)).front()));
  }
};

static HasTextInputState field(const std::string &text, size_t cursor) {
  HasTextInputState state;
  state.storage.insert(0, text);
  state.cursor_position = cursor;
  return state;
}

#if defined(__APPLE__)
static constexpr int PRIMARY_KEY = keys::LEFT_SUPER;
static constexpr int WORD_KEY = keys::LEFT_ALT;
static constexpr int OTHER_WORD_KEY = keys::LEFT_CONTROL;
#else
static constexpr int PRIMARY_KEY = keys::LEFT_CONTROL;
static constexpr int WORD_KEY = keys::LEFT_CONTROL;
static constexpr int OTHER_WORD_KEY = keys::LEFT_ALT;
#endif

int main() {
  {
    auto state = field("", 0);
    FakeKeys fake;
    fake.type("hi");
    check(edit_line_from_keys(state, fake.make()), "typing reports a change");
    check(state.text() == "hi", "typed ASCII lands in the field");
    check(state.cursor_position == 2, "cursor follows typed text");
  }

  {
    auto state = field("", 0);
    FakeKeys fake;
    fake.chars.push(0xE9);
    fake.chars.push(0x20AC);
    check(edit_line_from_keys(state, fake.make()),
          "UTF-8 typing reports a change");
    check(state.text() == "\xC3\xA9\xE2\x82\xAC",
          "multi-byte codepoints are UTF-8 encoded");
    check(state.cursor_position == 5,
          "cursor advances by bytes, not codepoints");
  }

  {
    auto state = field("", 0);
    FakeKeys fake;
    fake.chars.push(8);
    fake.chars.push(31);
    fake.chars.push('a');
    edit_line_from_keys(state, fake.make());
    check(state.text() == "a", "control codepoints are ignored");
  }

  {
    auto state = field("abc", 3);
    FakeKeys fake;
    fake.pressed = {keys::LEFT};
    check(edit_line_from_keys(state, fake.make()), "Left reports a change");
    check(state.cursor_position == 2, "Left moves the cursor back one char");
    fake.pressed = {keys::RIGHT};
    edit_line_from_keys(state, fake.make());
    check(state.cursor_position == 3, "Right moves the cursor forward");
    fake.pressed = {keys::HOME};
    edit_line_from_keys(state, fake.make());
    check(state.cursor_position == 0, "Home jumps to the start");
    fake.pressed = {keys::END};
    edit_line_from_keys(state, fake.make());
    check(state.cursor_position == 3, "End jumps to the end");
  }

  {
    auto state = field("hello", 5);
    FakeKeys fake;
    fake.down = {keys::LEFT_SHIFT};
    fake.pressed = {keys::LEFT};
    edit_line_from_keys(state, fake.make());
    check(state.has_selection(), "Shift+Left starts a selection");
    check(state.selected_text() == "o", "the selection covers the last char");
    FakeKeys typing;
    typing.type("y");
    edit_line_from_keys(state, typing.make());
    check(state.text() == "helly", "typing replaces the selection");
    check(!state.has_selection(), "the selection collapses after typing");
  }

  {
    auto state = field("hello", 5);
    FakeKeys fake;
    fake.down = {keys::LEFT_SHIFT};
    fake.pressed = {keys::HOME};
    check(edit_line_from_keys(state, fake.make()),
          "Shift+Home reports a change");
    check(state.cursor_position == 0, "Shift+Home moves to the start");
    check(state.selected_text() == "hello",
          "Shift+Home extends the selection to the start");

    auto from_start = field("hello", 0);
    fake.pressed = {keys::END};
    edit_line_from_keys(from_start, fake.make());
    check(from_start.cursor_position == 5, "Shift+End moves to the end");
    check(from_start.selected_text() == "hello",
          "Shift+End extends the selection to the end");
  }

  {
    auto state = field("hello world", 11);
    FakeKeys fake;
    fake.down = {WORD_KEY};
    fake.pressed = {keys::LEFT};
    edit_line_from_keys(state, fake.make());
    check(state.cursor_position == 6,
          "the word modifier plus Left jumps to the word start");
    fake.pressed = {keys::RIGHT};
    edit_line_from_keys(state, fake.make());
    check(state.cursor_position == 11,
          "the word modifier plus Right jumps to the word end");

    FakeKeys other;
    other.down = {OTHER_WORD_KEY};
    other.pressed = {keys::LEFT};
    edit_line_from_keys(state, other.make());
    check(state.cursor_position == 10,
          "the other modifier moves one char, not a word");
  }

  {
    auto state = field("hello world", 11);
    FakeKeys fake;
    fake.press_action(DefaultAction::TextDeleteWordBack);
    check(edit_line_from_keys(state, fake.make()),
          "word Backspace reports a change");
    check(state.text() == "hello ", "word Backspace deletes the word");
    check(state.cursor_position == 6, "cursor follows the word deletion");

    auto forward = field("hello world", 6);
    FakeKeys fwd;
    fwd.press_action(DefaultAction::TextDeleteWordForward);
    edit_line_from_keys(forward, fwd.make());
    check(forward.text() == "hello ", "word Delete deletes the next word");
  }

  {
    auto state = field("abc", 2);
    FakeKeys fake;
    fake.pressed = {keys::BACKSPACE};
    edit_line_from_keys(state, fake.make());
    check(state.text() == "ac", "Backspace deletes before the cursor");
    fake.pressed = {keys::DELETE_KEY};
    edit_line_from_keys(state, fake.make());
    check(state.text() == "a", "Delete removes at the cursor");
  }

  {
    auto state = field("hello world", 8);
    FakeKeys fake;
    fake.press_action(DefaultAction::TextDeleteLineBack);
    check(edit_command_from_keys(fake.make()) == EditCommand::DeleteLineBack,
          "the line-back chord reads as DeleteLineBack");
    check(edit_line_from_keys(state, fake.make()),
          "line Backspace reports a change");
    check(state.text() == "rld", "line Backspace deletes to the line start");
    check(state.cursor_position == 0, "cursor lands on the line start");
  }

#if defined(__APPLE__)
  {
    auto state = field("hello world", 5);
    FakeKeys fake;
    fake.press_action(DefaultAction::TextDeleteLineForward);
    check(edit_command_from_keys(fake.make()) ==
              EditCommand::DeleteLineForward,
          "Ctrl+K reads as DeleteLineForward");
    edit_line_from_keys(state, fake.make());
    check(state.text() == "hello", "Ctrl+K deletes to the line end");
    check(state.cursor_position == 5, "cursor stays put on a line-end delete");
  }
#endif

  {
    clipboard::MemoryProvider memory;
    clipboard::ScopedProvider scope(memory);
    auto state = field("hello", 5);

    FakeKeys select_all;
    select_all.press_action(DefaultAction::TextSelectAll);
    edit_line_from_keys(state, select_all.make());
    check(state.selected_text() == "hello", "SelectAll selects everything");

    FakeKeys copy;
    copy.press_action(DefaultAction::TextCopy);
    check(edit_line_from_keys(state, copy.make()), "Copy reports a change");
    check(clipboard::get_text() == "hello",
          "Copy puts the selection on the clipboard");
    check(state.text() == "hello", "Copy leaves the text alone");

    FakeKeys cut;
    cut.press_action(DefaultAction::TextCut);
    edit_line_from_keys(state, cut.make());
    check(state.text().empty(), "Cut removes the selection");
    check(clipboard::get_text() == "hello",
          "Cut keeps the text on the clipboard");

    clipboard::set_text("bye");
    FakeKeys paste;
    paste.press_action(DefaultAction::TextPaste);
    edit_line_from_keys(state, paste.make());
    check(state.text() == "bye", "Paste inserts the clipboard text");
    check(state.cursor_position == 3, "cursor lands after the paste");
  }

  {
    auto state = field("", 0);
    FakeKeys typing;
    typing.type("a");
    edit_line_from_keys(state, typing.make());
    check(state.text() == "a", "typed char is in place before undo");

    FakeKeys undo_keys;
    undo_keys.press_action(DefaultAction::TextUndo);
    edit_line_from_keys(state, undo_keys.make());
    check(state.text().empty(), "the undo chord undoes the typing");

    FakeKeys redo_keys;
    redo_keys.press_action(DefaultAction::TextRedo);
    edit_line_from_keys(state, redo_keys.make());
    check(state.text() == "a", "the redo chord redoes it");
  }

  {
    // Exact modifiers: an extra modifier disqualifies the chord.
    clipboard::MemoryProvider memory;
    clipboard::ScopedProvider scope(memory);
    clipboard::set_text("keep");
    auto state = field("hello", 5);
    state.selection_anchor = 0;

    FakeKeys extra_shift_copy;
    extra_shift_copy.down = {PRIMARY_KEY, keys::LEFT_SHIFT};
    extra_shift_copy.pressed = {keys::C};
    check(!edit_command_from_keys(extra_shift_copy.make()),
          "primary+Shift+C is not Copy");
    check(!edit_line_from_keys(state, extra_shift_copy.make()),
          "primary+Shift+C changes nothing");
    check(clipboard::get_text() == "keep",
          "primary+Shift+C leaves the clipboard alone");

    FakeKeys shift_backspace;
    shift_backspace.down = {keys::LEFT_SHIFT};
    shift_backspace.pressed = {keys::BACKSPACE};
    check(!edit_command_from_keys(shift_backspace.make()),
          "Shift+Backspace is not DeleteBack");
    edit_line_from_keys(state, shift_backspace.make());
    check(state.text() == "hello", "Shift+Backspace deletes nothing");

    FakeKeys bare_z;
    bare_z.pressed = {keys::Z};
    check(!edit_command_from_keys(bare_z.make()),
          "Z with no modifier is not an edit command");

    FakeKeys extra_alt_undo;
    extra_alt_undo.down = {PRIMARY_KEY, keys::LEFT_ALT};
    extra_alt_undo.pressed = {keys::Z};
    check(!edit_command_from_keys(extra_alt_undo.make()),
          "primary+Alt+Z is not Undo");
  }

  {
    auto state = field("hello", 5);
    state.readonly = true;

    FakeKeys typing;
    typing.type("nope");
    auto keys = typing.make();
    check(!edit_line_from_keys(state, keys),
          "readonly typing reports no change");
    check(state.text() == "hello", "readonly typing inserts nothing");
    state.readonly = false;
    edit_line_from_keys(state, keys);
    check(state.text() == "hello",
          "readonly drains the char queue instead of deferring it");
    state.readonly = true;

    FakeKeys backspace;
    backspace.pressed = {keys::BACKSPACE};
    edit_line_from_keys(state, backspace.make());
    check(state.text() == "hello", "readonly Backspace deletes nothing");

    clipboard::MemoryProvider memory;
    clipboard::ScopedProvider scope(memory);
    clipboard::set_text("paste");
    FakeKeys paste;
    paste.press_action(DefaultAction::TextPaste);
    edit_line_from_keys(state, paste.make());
    check(state.text() == "hello", "readonly Paste inserts nothing");

    FakeKeys select_all;
    select_all.press_action(DefaultAction::TextSelectAll);
    edit_line_from_keys(state, select_all.make());
    check(state.selected_text() == "hello",
          "readonly SelectAll still selects");

    FakeKeys copy;
    copy.press_action(DefaultAction::TextCopy);
    edit_line_from_keys(state, copy.make());
    check(clipboard::get_text() == "hello", "readonly Copy still copies");

    FakeKeys cut;
    cut.press_action(DefaultAction::TextCut);
    edit_line_from_keys(state, cut.make());
    check(state.text() == "hello", "readonly Cut deletes nothing");

    FakeKeys left;
    left.pressed = {keys::LEFT};
    check(edit_line_from_keys(state, left.make()),
          "readonly Left still moves the cursor");
    check(state.cursor_position == 0,
          "readonly Left collapses the selection to its start");
  }

  {
    auto state = field("hello", 5);
    const LineEditKeys empty;
    check(!edit_command_from_keys(empty), "empty keys give no command");
    check(!edit_line_from_keys(state, empty),
          "empty keys report no change");
    check(state.text() == "hello" && state.cursor_position == 5,
          "empty keys leave the field untouched");
    check(!update_raw_text_edit(state, 0.016f, empty),
          "empty keys drive the raw update without crashing");

    LineEditKeys chars_only;
    std::queue<int> queue;
    queue.push('!');
    chars_only.get_char = [&queue]() {
      if (queue.empty())
        return 0;
      int cp = queue.front();
      queue.pop();
      return cp;
    };
    check(edit_line_from_keys(state, chars_only),
          "a get_char-only bundle still types");
    check(state.text() == "hello!", "the typed char landed");

    LineEditKeys pressed_only;
    pressed_only.is_pressed = [](int key) { return key == keys::LEFT; };
    check(edit_line_from_keys(state, pressed_only),
          "an is_pressed-only bundle still moves");
    check(state.cursor_position == 5, "the cursor moved back one char");
  }

  {
    // The raw update and edit_line_from_keys share ordering: typed chars
    // run before cursor motion, so Left collapses after the insert.
    auto state = field("abc", 3);
    state.selection_anchor = 0;
    FakeKeys fake;
    fake.type("x");
    fake.pressed = {keys::LEFT};
    edit_line_from_keys(state, fake.make());
    check(state.text() == "x", "typing replaced the selection");
    check(state.cursor_position == 0,
          "Left ran after the insert, not before it");

    auto raw = field("abc", 3);
    FakeKeys move_only;
    move_only.pressed = {keys::LEFT};
    check(!update_raw_text_edit(raw, 0.016f, move_only.make()),
          "the raw update does not count pure motion as a change");
    check(raw.cursor_position == 2, "the raw cursor still moved");
    check(edit_line_from_keys(raw, move_only.make()),
          "edit_line_from_keys counts the same motion as a change");
  }

  printf("edit_line_keys_test: %d/%d checks passed\n", checks_passed,
         checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
