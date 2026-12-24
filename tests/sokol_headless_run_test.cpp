#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#include <cstdio>
#include <cstdlib>

#include <unistd.h>

namespace g = afterhours::graphics;
using afterhours::Color;

static bool returned_from_run = false;

static int checks = 0;
static int failures = 0;

static void check(bool condition, const char *message) {
  ++checks;
  if (condition) return;
  ++failures;
  std::fprintf(stderr, "FAIL: %s\n", message);
}

namespace {
int fake_opens = 0;
int fake_closes = 0;
bool fake_ready = false;
} // namespace

int main() {
  // Config::audio on sokol, through a fake device: this test must not
  // open Core Audio to prove the backend asks. The real hook is three
  // pointers into audio_helpers.h, registered when that header is
  // included; this file does not include it, which is the first case.
  check(!afterhours::audio_device::open_requested("Config::audio"),
        "audio with no plugin included is refused, not ignored");
  afterhours::audio_device::register_hooks(
      {[] {
         ++fake_opens;
         fake_ready = true;
         return true;
       },
       [] {
         ++fake_closes;
         fake_ready = false;
       },
       [] { return fake_ready; }});
  // A device the game opened itself is not the backend's to close.
  fake_ready = true;
  check(afterhours::audio_device::open_requested("Config::audio"),
        "an already-open device satisfies the request");
  afterhours::audio_device::close_if_owned();
  check(fake_opens == 0 && fake_closes == 0 && fake_ready,
        "the backend neither reopens nor closes the game's device");
  fake_ready = false;
  bool audio_open_in_init = false;
  bool audio_open_in_cleanup = false;

  std::atexit([] {
    if (returned_from_run) return;
    std::fprintf(stderr, "FAIL: the process exited inside run()\n");
    _exit(1);
  });
  int inits = 0, frames = 0, cleanups = 0;
  bool headless_in_frame = false;
  bool painted = false;

  g::RunConfig cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 48;
  cfg.audio = true;
  cfg.init = [&] { inits++; audio_open_in_init = fake_ready; };
  cfg.frame = [&] {
    frames++;
    headless_in_frame = g::is_headless();
    g::begin_frame();
    afterhours::draw_rectangle(RectangleType{0, 0, 64, 48}, Color{0, 255, 0, 255});
    g::end_frame();
    if (frames == 3) {
      const auto capture =
          afterhours::capture_render_texture_rgba(g::get_render_texture());
      painted = capture && capture->pixels.size() >= 4 &&
                capture->pixels[1] > 249 && capture->pixels[0] < 6;
      g::request_quit();
    }
  };
  cfg.cleanup = [&] { cleanups++; audio_open_in_cleanup = fake_ready; };

  g::run(cfg);
  returned_from_run = true;

  check(inits == 1, "init runs once");
  check(frames == 3, "frames run until request_quit");
  check(cleanups == 1, "cleanup runs once");
  check(headless_in_frame, "frames run headless, with no window");
  check(painted, "drawing reaches the offscreen target");
  check(!g::is_headless(), "run shuts the headless device down");
  check(audio_open_in_init, "RunConfig::audio opens before init loads sounds");
  check(audio_open_in_cleanup, "the device is still open during cleanup");
  check(fake_opens == 1 && fake_closes == 1 && !fake_ready,
        "run opens the audio device once and closes what it opened");

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
