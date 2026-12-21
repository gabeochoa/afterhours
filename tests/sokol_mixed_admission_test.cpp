// The sokol callback itself, with typed events: a click lands before the cap,
// a held key and a pointer move run at it, and a timer demand is the only
// thing running in between. No window -- sokol_frame_cb and sokol_event_cb are
// the production functions, and the display-link schedule no-ops until the
// backend is initialised.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

namespace md = afterhours::graphics::metal_detail;
namespace fl = afterhours::frame_loop;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static int frames = 0;
static void sleep_ms(int ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}
static void key(sapp_event_type type, int code) {
  sapp_event ev{};
  ev.type = type;
  ev.key_code = static_cast<sapp_keycode>(code);
  md::sokol_event_cb(&ev);
}

int main() {
  printf("=== sokol mixed admission ===\n\n");
  stm_setup();
  md::g_frame_fn = [] { frames++; };
  fl::clear_cadence_demands();
  fl::reset_stats();

  // Capped at 20, which is the host that used to discard every wake.
  fl::set_mode(fl::Mode::Continuous);
  md::g_target_fps = 20;
  md::g_cadence.configure(fl::Mode::Continuous, 20);
  md::g_cadence.prime();
  md::sokol_frame_cb();
  md::sokol_frame_cb();
  check(frames == 1, "the cap holds between callbacks");
  key(SAPP_EVENTTYPE_KEY_DOWN, 65);
  md::sokol_frame_cb();
  check(frames == 2 && fl::last_frame_decision().admission ==
                            fl::Admission::Immediate,
          "a key press draws before the cap");
  check(fl::contains(fl::last_frame_decision().reasons,
                     fl::FrameReason::Input),
        "and the frame says input asked for it");
  md::sokol_frame_cb();
  check(frames == 2, "the key still being held does not bypass the cap");
  sleep_ms(60);
  md::sokol_frame_cb();
  check(frames == 3 && fl::last_frame_decision().admission ==
                            fl::Admission::Continuous,
          "but it is a continuous demand when the cap comes due");
  key(SAPP_EVENTTYPE_KEY_UP, 65);
  md::sokol_frame_cb();
  check(frames == 4, "releasing it is an edge of its own");

  // On demand: a timer, then nothing, then a pointer move the cap defers.
  fl::set_mode(fl::Mode::OnDemand);
  md::g_cadence.configure(fl::Mode::OnDemand, 20);
  fl::request_periodic("timers", 0.08);
  md::sokol_frame_cb();
  check(frames == 4, "a periodic demand is not due at once");
  sleep_ms(90);
  md::sokol_frame_cb();
  check(frames == 5 && fl::last_frame_decision().admission ==
                            fl::Admission::Periodic,
          "and draws when its interval is up");
  fl::clear_cadence_demand("timers");
  sleep_ms(90);
  md::sokol_frame_cb();
  check(frames == 5, "withdrawing it leaves the host idle");

  sapp_event move{};
  move.type = SAPP_EVENTTYPE_MOUSE_MOVE;
  move.mouse_x = 40.f;
  move.mouse_y = 40.f;
  move.mouse_dx = 5.f;
  md::sokol_event_cb(&move);
  md::sokol_frame_cb();
  check(frames == 6, "a move after an idle stretch draws at once");
  move.mouse_dx = 5.f;
  md::sokol_event_cb(&move);
  md::sokol_frame_cb();
  check(frames == 6, "the next move in the gesture waits for the cap");
  sleep_ms(60);
  md::sokol_frame_cb();
  check(frames == 7,
        "and its delta was still there when the cap came due");

  fl::request_frame(fl::FrameReason::Async);
  md::sokol_frame_cb();
  check(frames == 8 && fl::contains(fl::last_frame_decision().reasons,
                                     fl::FrameReason::Async),
        "a worker completion draws in on-demand too");

  fl::clear_cadence_demands();
  fl::reset_stats();
  fl::set_mode(fl::Mode::Continuous);
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
