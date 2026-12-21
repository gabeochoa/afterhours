// Sokol focus events, and a capped host drawing for them. AppKit's exposure,
// occlusion, backing and activation observer is windowed-only and is in the
// probe log on the PR; what can be driven here is the sokol half.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/plugins/input_system.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#include <cstdio>
#include <string>

using namespace afterhours;
namespace md = graphics::metal_detail;
namespace fl = frame_loop;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static void send(sapp_event_type type) {
  sapp_event ev{};
  ev.type = type;
  ev.window_width = 800;
  ev.window_height = 600;
  ev.framebuffer_width = 1600;
  ev.framebuffer_height = 1200;
  md::sokol_event_cb(&ev);
}

int main() {
  printf("=== sokol window lifecycle ===\n\n");
  stm_setup();
  window_events::clear();
  md::input_state() = {};
  fl::clear_cadence_demands();
  fl::reset_stats();
  int frames = 0;
  md::g_frame_fn = [&] { frames++; };
  fl::set_mode(fl::Mode::Continuous);
  md::g_target_fps = 10; // a cap an exposed window used to wait out
  md::g_cadence.configure(fl::Mode::Continuous, 10);
  md::g_cadence.prime();
  md::sokol_frame_cb();
  md::sokol_frame_cb();
  check(frames == 1, "the cap holds");

  send(SAPP_EVENTTYPE_FOCUSED);
  auto evs = window_events::take();
  check(evs.size() == 1 && evs[0].type == window_events::Type::Focused &&
            evs[0].scale == 2.f,
        "key status is an event with the backing scale, not a private bool");
  check(window_events::focused(), "and pollable");
  md::sokol_frame_cb();
  check(frames == 2, "a capped host draws for it before the cap");

  sapp_event key{};
  key.type = SAPP_EVENTTYPE_KEY_DOWN;
  key.key_code = static_cast<sapp_keycode>(keys::A);
  md::sokol_event_cb(&key);
  md::sokol_frame_cb();
  check(input::pending_activity().held, "the key is held");
  send(SAPP_EVENTTYPE_UNFOCUSED);
  check(!input::pending_activity().held,
        "losing key status releases it, since the release will never arrive");
  evs = window_events::take();
  check(evs.size() == 1 && evs[0].type == window_events::Type::Unfocused,
        "and says so");
  md::sokol_frame_cb();

  send(SAPP_EVENTTYPE_ICONIFIED);
  send(SAPP_EVENTTYPE_RESTORED);
  evs = window_events::take();
  check(evs.size() == 2 && evs[0].type == window_events::Type::Occluded &&
            evs[1].type == window_events::Type::Revealed,
        "miniaturize and restore still arrive");
  md::sokol_frame_cb();
  check(frames == 5, "one frame for the pair, not one each");
  check(fl::contains(fl::last_frame_decision().reasons,
                     fl::FrameReason::Window),
        "admitted for the window");

  window_events::clear();
  fl::reset_stats();
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
