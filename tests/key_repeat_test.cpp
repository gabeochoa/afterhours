// key_repeat_test.cpp
// Type a note, then hold Backspace. Characters already reach input:: on
// main, so the note was never the problem; the repeat query was, because
// an injected first press answered as a repeat too and there was no way
// to inject a real one. Each frame below says what press, repeat, the
// collector, and the text field each saw.

#define AFTERHOURS_NO_IMM_TEXT_INPUT

#include <cstdio>
#include <string>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/e2e_testing/test_input.h>
#include <afterhours/src/plugins/ui/text_input/raw_text_edit.h>

using namespace afterhours;
namespace inj = testing::input_injector;
namespace ti = testing::test_input;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main() {
  std::printf("=== key repeat ===\n\n");
  ti::detail::test_mode = true;
  ti::reset_all();

  text_input::RawTextEdit note;
  ti::push_text("stone");
  text_input::update_raw_text_edit(note, 0.016f);
  std::printf("  typed a note         text '%s'\n", note.text().c_str());
  check(note.text() == "stone", "injected characters type through input::");

  // A frame of Backspace: reset, ask every door, then let the field run.
  auto frame = [&](const char *label) {
    ti::reset_frame();
    const bool press = input::is_key_pressed(keys::BACKSPACE);
    const bool repeat = input::is_key_pressed_repeat(keys::BACKSPACE);
    const bool graphics_repeat =
        graphics::is_key_pressed_repeat(keys::BACKSPACE);
    text_input::update_raw_text_edit(note, 0.016f);
    std::printf("  %-20s press %d repeat %d down %d  text '%s'\n", label,
                press, repeat, inj::peek_key_down(keys::BACKSPACE),
                note.text().c_str());
    check(repeat == graphics_repeat,
          "input:: and graphics:: agree about repeat");
    return std::pair{press, repeat};
  };

  inj::set_key_down(keys::BACKSPACE);
  auto edges = frame("backspace down");
  check(edges.first && !edges.second,
        "the first press is a press and not a repeat");
  check(note.text() == "ston", "it deletes exactly one character");

  edges = frame("still held, no repeat");
  check(!edges.first && !edges.second && note.text() == "ston",
        "holding alone doesn't keep deleting; the OS supplies repeats");

  for (const char *expected : {"sto", "st", "s"}) {
    check(ti::repeat_key(keys::BACKSPACE), "a held key accepts a repeat");
    edges = frame("repeat");
    check(!edges.first && edges.second,
          "a repeat is a repeat and not a press");
    check(note.text() == expected, "each repeat deletes one more");
  }

  inj::set_key_up(keys::BACKSPACE);
  check(!ti::repeat_key(keys::BACKSPACE),
        "a key that isn't down refuses a repeat");
  edges = frame("released");
  check(!edges.first && !edges.second && note.text() == "s",
        "nothing deletes after the release");

  // A repeat in flight when the hold ends belonged to that hold.
  ti::reset_all();
  inj::set_key_down(keys::A);
  ti::reset_frame();
  check(ti::repeat_key(keys::A), "repeat queued");
  inj::set_key_up(keys::A);
  ti::reset_frame();
  check(!input::is_key_pressed_repeat(keys::A),
        "releasing cancels a repeat that hadn't landed");

  // Every reader in a repeat frame sees it, like a press.
  ti::reset_all();
  inj::set_key_down(keys::A);
  ti::reset_frame();
  ti::repeat_key(keys::A);
  ti::reset_frame();
  check(inj::consume_repeat(keys::A) && inj::consume_repeat(keys::A),
        "two readers share one repeat frame");
  ti::reset_frame();
  check(!inj::consume_repeat(keys::A), "and it's spent after that frame");

  // The collector keeps the two lists apart now, which is what
  // pressed_or_repeat was always supposed to be reading.
  {
    ti::reset_all();
    Entity entity;
    input::InputCollector collector;
    input::ProvidesMaxGamepadID pads;
    input::ProvidesInputMapping mapper{
        {{1, {input::KeyChord{keys::BACKSPACE}}}}};
    input::InputSystem system;
    auto collect = [&] {
      ti::reset_frame();
      system.for_each_with(entity, collector, pads, mapper, 0.016f);
      std::printf("  collector            pressed %zu repeat %zu held %zu\n",
                  collector.inputs_pressed.size(),
                  collector.inputs_pressed_repeat.size(),
                  collector.inputs.size());
    };
    inj::set_key_down(keys::BACKSPACE);
    collect();
    check(collector.inputs_pressed.size() == 1 &&
              collector.inputs_pressed_repeat.empty(),
          "first press: the pressed list alone");
    ti::repeat_key(keys::BACKSPACE);
    collect();
    check(collector.inputs_pressed.empty() &&
              collector.inputs_pressed_repeat.size() == 1 &&
              collector.inputs.size() == 1,
          "repeat: the repeat list, still held, no second press");
    collect();
    check(collector.inputs_pressed.empty() &&
              collector.inputs_pressed_repeat.empty(),
          "and a quiet held frame after that");
  }

  ti::reset_all();
  ti::detail::test_mode = false;
  std::printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
