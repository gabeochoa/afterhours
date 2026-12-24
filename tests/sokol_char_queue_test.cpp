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

static std::string read_all() {
  std::string out;
  for (int cp = g::get_char_pressed(); cp > 0; cp = g::get_char_pressed())
    out += static_cast<char>(cp);
  return out;
}

static void end_frame() { g::metal_detail::input_begin_frame(); }

int main() {
  printf("=== sokol char queue ===\n\n");
  end_frame();

  type_text("the quick");
  check(read_all() == "the quick", "a run a field reads arrives in order");
  end_frame();

  type_text("leaked");
  end_frame();
  check(read_all().empty(), "unread characters die with their frame");
  type_text("lands");
  check(read_all() == "lands", "the next field reads only its own typing");
  end_frame();

  type_text("abc");
  end_frame();
  end_frame();
  type_text("d");
  check(read_all() == "d", "two frames later there's still nothing left");
  end_frame();

  type_text("abcdef");
  check(g::get_char_pressed() == 'a', "the first character reads");
  check(g::get_char_pressed() == 'b', "and the second");
  end_frame();
  check(read_all().empty(), "the unread tail goes with the frame");

  for (int i = 0; i < 40; i++) {
    type_text("xyzz");
    if (i % 2)
      (void)read_all();
    end_frame();
  }
  type_text("ok");
  check(read_all() == "ok", "the ring replays nothing after wrapping");
  end_frame();

  type_char(0x7F);
  type_char('\r');
  type_char('a');
  check(read_all() == "a", "control codes stay out of the queue");
  end_frame();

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
