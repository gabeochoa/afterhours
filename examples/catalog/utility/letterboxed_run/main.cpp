// A fixed 320x240 canvas in a wider window, with the loop doing the wiring.
//
// The frame draws and nothing else. graphics::run() initialises graphics,
// brackets the render texture, letterboxes it into the window and swaps,
// which replaces the init(Config) call, the render texture the game used to
// carry, the Y-flipped blit and the hidden-window special case. Take
// `present` out and this is the manual run() it always was.
//
// Headless here so `make test` can run it; DisplayMode::Windowed is the only
// change a game makes, and the screenshot request works the same either way.

#include <cstdio>
#include <filesystem>

#include "../../../../src/drawing_helpers.h"
#include "../../../../src/graphics.h"

namespace graphics = afterhours::graphics;

int main() {
  const auto png =
      std::filesystem::temp_directory_path() / "letterboxed_run.png";
  int frames = 0;

  graphics::RunConfig config;
  config.display = graphics::DisplayMode::Headless;
  config.present = graphics::PresentMode::Letterbox;
  config.width = 640;
  config.height = 360;
  config.logical_width = 320;
  config.logical_height = 240;
  config.fps_overlay = true;
  config.max_frames = 10;
  config.frame = [&] {
    graphics::clear_background(afterhours::Color{24, 90, 60, 255});
    afterhours::draw_rectangle(RectangleType{157, 0, 6, 240},
                               afterhours::Color{240, 240, 230, 255});
    afterhours::draw_rectangle(RectangleType{16, 80, 14, 80},
                               afterhours::Color{255, 128, 0, 255});
    if (++frames == 10)
      graphics::request_presented_screenshot(png);
  };
  graphics::run(config);

  const auto state = graphics::runner_state();
  std::printf("ran %d frames, %d presented screenshot to %s\n", state.frames,
              state.screenshots, png.string().c_str());
  return frames == 10 && state.screenshots == 1 ? 0 : 1;
}
