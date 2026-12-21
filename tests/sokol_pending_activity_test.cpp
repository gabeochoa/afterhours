// Sokol's pending input from typed events, with no window: the snapshot a
// host samples instead of reading metal_detail::InputState by hand.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/plugins/input_system.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#include <cstdio>
#include <string>

using namespace afterhours;
namespace md = graphics::metal_detail;
using Bits = input_activity::Bits;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static void send(sapp_event ev) { md::sokol_event_cb(&ev); }

int main() {
  printf("=== sokol pending activity ===\n\n");
  window_events::clear();
  md::input_state() = {};
  frame_loop::reset_stats();

  check(!input::pending_activity().wants_frame(), "idle to begin with");

  sapp_event ch{};
  ch.type = SAPP_EVENTTYPE_CHAR;
  ch.char_code = 'x';
  send(ch);
  ch.char_code = 0x7F; // backspace as a character: queues nothing
  const auto after_text = input::pending_activity();
  send(ch);
  check(after_text.contains(Bits::Text), "a character is pending");
  check(input::pending_activity().generation == after_text.generation,
        "a control code that queues nothing is not an event");
  check(input::pending_activity().contains(Bits::Text) &&
            input::get_char_pressed() == 'x',
        "sampling did not eat the character");
  check(!input::pending_activity().contains(Bits::Text),
        "reading it did");

  sapp_event key{};
  key.type = SAPP_EVENTTYPE_KEY_DOWN;
  key.key_code = static_cast<sapp_keycode>(keys::A);
  send(key);
  auto pressed = input::pending_activity();
  check(pressed.contains(Bits::Key) && pressed.held,
        "a press is an edge and a held key");
  md::input_begin_frame();
  auto held = input::pending_activity();
  check(held.held && !held.contains(Bits::Key),
        "after the frame it is only held, so a UI need not run at panel rate");
  key.type = SAPP_EVENTTYPE_KEY_UP;
  send(key);
  check(input::pending_activity().contains(Bits::Key) &&
            !input::pending_activity().held,
        "the release is an edge of its own");
  md::input_begin_frame();

  sapp_event move{};
  move.type = SAPP_EVENTTYPE_MOUSE_MOVE;
  move.mouse_x = 10.f;
  move.mouse_dx = 4.f;
  send(move);
  sapp_event scroll{};
  scroll.type = SAPP_EVENTTYPE_MOUSE_SCROLL;
  scroll.scroll_y = -2.f;
  send(scroll);
  auto pointer = input::pending_activity();
  check(pointer.contains(Bits::Pointer) && pointer.contains(Bits::Wheel),
        "a move and a wheel delta are separate bits");
  check(input::get_mouse_wheel_move() == -2.f,
        "and the delta is still whole");
  md::input_begin_frame();
  check(!input::pending_activity().any(), "the frame boundary clears them");

  sapp_event resized{};
  resized.type = SAPP_EVENTTYPE_RESIZED;
  resized.window_width = 800;
  resized.window_height = 600;
  resized.framebuffer_width = 1600;
  resized.framebuffer_height = 1200;
  send(resized);
  check(input::pending_activity().contains(Bits::Window) &&
            window_events::pending_count() == 1,
        "a resize is pending and its event is still queued");
  window_events::take();
  check(input::pending_activity().contains(Bits::Window),
        "taking the queue early does not lose the wake");
  md::input_begin_frame();

  sapp_event focus{};
  focus.type = SAPP_EVENTTYPE_FOCUSED;
  send(focus);
  check(input::pending_activity().contains(Bits::Window),
        "focus counts as window activity");
  md::input_begin_frame();
  window_events::clear();
  frame_loop::reset_stats();

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
