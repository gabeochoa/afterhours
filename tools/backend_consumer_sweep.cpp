// One small consumer, linked and run per backend.
//
// CI used to compile ah.h with -c for none, raylib and sokol, which is how
// sokol shipped a public take_screenshot referencing a symbol that did
// not exist: a declaration compiles, a call links. This calls the public
// doors a game calls in its first hour -- graphics, capture, input,
// sound, files, crash reporting, a UI config -- and asserts only what is
// true on every backend it runs on. Behaviour belongs to the shared
// tests; this job is for missing symbols and backend-only breakage.

#define FMT_HEADER_ONLY
#include <fmt/format.h>

#define AFTER_HOURS_IMM_UI
#include <afterhours/ah.h>
#include <afterhours/src/plugins/crash_handler.h>
#include <afterhours/src/plugins/files.h>
#include <afterhours/src/plugins/sound_system.h>
#include <afterhours/src/plugins/ui.h>
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include <afterhours/src/graphics.h>
#endif

#include <cstdio>
#include <filesystem>
#include <vector>

using namespace afterhours;

static int failures = 0;
static void check(bool ok, const char *what) {
  if (!ok) {
    std::printf("  FAIL: %s\n", what);
    failures++;
  }
}

int main() {
  const auto dir = std::filesystem::temp_directory_path() / "afh-sweep";
  std::filesystem::create_directories(dir);

  crash::install((dir / "crash.txt").string().c_str());

  // Files, including the .cpp a consumer has to compile beside the header.
  check(files::write_string_atomic(dir / "save.txt", "sweep"),
        "write_string_atomic");
  check(files::read_string(dir / "save.txt") == "sweep", "read_string");
  check(!files::get_executable_dir().empty(), "get_executable_dir");

  // A UI config through the builders games chain.
  const auto config = ui::imm::ComponentConfig{}
                          .with_size({ui::pixels(200), ui::pixels(48)})
                          .with_label("sweep")
                          .with_corner_radius(8);
  check(config.label == "sweep", "ComponentConfig builders");

  // Sound through the plugin, not only the wrappers under it.
  InitAudioDevice();
  std::vector<float> tone(4410, 0.25f);
  const auto wav = dir / "tone.wav";
  check(export_wav(wav.string().c_str(), tone, 44100, 1), "export_wav");
  auto &sounds = sound_system::SoundLibrary::get();
  sounds.load(wav.string().c_str(), "tone");
  sounds.play("tone");
  (void)sounds.is_playing("tone");
  sounds.pause("tone");
  sounds.resume("tone");
  sounds.stop("tone");
  CloseAudioDevice();

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  graphics::Config graphics_config;
  graphics_config.display = graphics::DisplayMode::Headless;
  graphics_config.width = 320;
  graphics_config.height = 200;
  graphics_config.title = "backend consumer sweep";
  if (!graphics::init(graphics_config)) {
    std::printf("  headless graphics unavailable; link proof only\n");
  } else {
    graphics::begin_frame();
    graphics::clear_background(Color{20, 24, 32, 255});
    draw_rectangle(RectangleType{20, 20, 120, 60}, Color{70, 140, 255, 255});
    draw_circle(220, 100, 36, Color{255, 190, 80, 255});
    graphics::end_frame();
    check(graphics::get_screen_width() > 0, "get_screen_width");
    (void)graphics::get_frame_time();
    (void)graphics::get_fps();
    (void)graphics::is_key_down(65);
    (void)graphics::is_mouse_button_down(0);
    (void)graphics::get_mouse_position();
    check(graphics::capture_frame(dir / "frame.png"), "capture_frame");
    check(std::filesystem::exists(dir / "frame.png"), "capture wrote a file");
    // The call that did not link on sokol. Raylib's own TakeScreenshot
    // reads a window headless never opened, so the file is only asserted
    // where the backend promises one.
    graphics::take_screenshot((dir / "shot.png").string().c_str());
#if defined(AFTER_HOURS_SOKOL)
    check(std::filesystem::exists(dir / "shot.png"),
          "sokol take_screenshot wrote a file");
#endif
    graphics::shutdown();
  }
#else
  // The recording backend still has to answer the draw doors.
  draw_rectangle(RectangleType{20, 20, 120, 60}, Color{70, 140, 255, 255});
#endif

  crash::uninstall();
  std::printf(failures ? "backend sweep FAILED (%d)\n" : "backend sweep ok\n",
              failures);
  return failures ? 1 : 0;
}
