// sokol_char_queue_test.cpp -- hanabi #609, the backend half: sokol's ring
// buffer drops the characters a frame didn't read.
//
// input_begin_frame() already cleared keys, buttons, wheel and the key queue
// after each frame callback. The character queue was the one thing it left,
// so a run typed at a disabled or absent field waited there for the next live
// field to prepend to its own typing.
//
// These drive the real event callback with CHAR events and read the queue the
// way a widget does. No window and no GPU session: the input state is plain
// data, and sokol_wrappers_test already covers the key queue the same way. It
// gets its own file because that suite opens a Metal session it can't reopen,
// and CI machines without a GPU skip the rest of it.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#include <cstdio>
#include <string>

namespace g = afterhours::graphics;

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

// One CHAR event, exactly as sokol_app delivers a keystroke.
static void type_char(uint32_t codepoint) {
  sapp_event ev{};
  ev.type = SAPP_EVENTTYPE_CHAR;
  ev.char_code = codepoint;
  g::metal_detail::sokol_event_cb(&ev);
}

static void type_text(const std::string &text) {
  for (char c : text)
    type_char(static_cast<unsigned char>(c));
}

// What a focused field's read loop collects.
static std::string read_all() {
  std::string out;
  for (int cp = g::get_char_pressed(); cp > 0; cp = g::get_char_pressed())
    out += static_cast<char>(cp);
  return out;
}

// The loop's own per-frame cleanup, called after the app's frame callback.
static void end_frame() { g::metal_detail::input_begin_frame(); }

int main() {
  printf("=== sokol char queue ===\n\n");
  end_frame();

  // Ordinary typing is untouched: a run arrives whole and in order.
  type_text("the quick");
  check(read_all() == "the quick", "a run a field reads arrives in order");
  end_frame();

  // The bug. Nobody read "leaked" -- the field was disabled, or no field was
  // up at all -- so it must not be waiting for the next reader.
  type_text("leaked");
  end_frame();
  check(read_all().empty(), "unread characters die with their frame");
  type_text("lands");
  check(read_all() == "lands", "the next field reads only its own typing");
  end_frame();

  // Two idle frames, as the entry's acceptance test runs them.
  type_text("abc");
  end_frame();
  end_frame();
  type_text("d");
  check(read_all() == "d", "two frames later there's still nothing left");
  end_frame();

  // A field that reads part of a run leaves the rest to the frame, not to
  // whoever reads next. Max-length fields don't stop reading today, but a
  // hand-drawn one that takes a character a frame would otherwise smear a
  // paste across screens.
  type_text("abcdef");
  check(g::get_char_pressed() == 'a', "the first character reads");
  check(g::get_char_pressed() == 'b', "and the second");
  end_frame();
  check(read_all().empty(), "the unread tail goes with the frame");

  // The ring keeps working after a drain: head follows tail rather than
  // resetting, so a wrapped queue doesn't replay old slots.
  for (int i = 0; i < 40; i++) {
    type_text("xyzz");
    if (i % 2)
      (void)read_all();
    end_frame();
  }
  type_text("ok");
  check(read_all() == "ok", "the ring replays nothing after wrapping");
  end_frame();

  // Control codes were never queued, and still aren't. macOS sends DEL for
  // Backspace as a CHAR event.
  type_char(0x7F);
  type_char('\r');
  type_char('a');
  check(read_all() == "a", "control codes stay out of the queue");
  end_frame();

  // Non-ASCII codepoints survive the round trip, and an unread one is
  // dropped like any other.
  type_char(0x00E9); // é
  type_char(0x4E2D); // 中
  check(g::get_char_pressed() == 0x00E9, "é reads back");
  end_frame();
  check(g::get_char_pressed() == 0, "an unread 中 doesn't wait around");

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
