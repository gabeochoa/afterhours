// One window per process: raylib keeps the first hidden state.
// AFTERHOURS_WINDOW_TEST=hidden|visible ./output/windowed_present_test

#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const std::string &what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

static g::RunState one_run(unsigned int flags, const char *title,
                           const std::filesystem::path &shot,
                           const std::filesystem::path &screen) {
  int frames = 0;
  double handed_dt = 0.0;
  g::RunConfig run;
  run.present = g::PresentMode::Letterbox;
  run.width = 640;
  run.height = 360;
  run.logical_width = 320;
  run.logical_height = 240;
  run.title = title;
  run.flags = flags;
  run.fps_overlay = true;
  run.max_frames = 12;
  run.frame = [&] {
    frames++;
    handed_dt += g::get_delta_time();
    check(g::get_frame_time() == g::get_delta_time(),
          "both dt spellings agree");
    g::clear_background(Color{24, 90, 60, 255});
    draw_rectangle(RectangleType{157, 0, 6, 240}, Color{240, 240, 230, 255});
    draw_rectangle(RectangleType{16, 80, 14, 80}, Color{255, 128, 0, 255});
    draw_rectangle(RectangleType{276, 16, 28, 28}, Color{40, 90, 255, 255});
    if (frames == 6)
      g::request_presented_screenshot(shot);
  };
  run.cleanup = [&] {
    // The compositor's last swap is the only evidence the blit landed.
    if (!screen.empty()) {
      raylib::Image img = raylib::LoadImageFromScreen();
      if (img.data) {
        raylib::ExportImage(img, screen.string().c_str());
        raylib::UnloadImage(img);
      }
    }
  };
  g::run(run);
  std::printf("  %s: %d frames, %d swaps, %d skipped, %d screenshots, "
              "handed dt %.3fs\n",
              title, g::runner_state().frames, g::runner_state().swaps,
              g::runner_state().skipped_swaps, g::runner_state().screenshots,
              handed_dt);
  check(handed_dt > 0.0,
        "the game was handed time, hidden window or not");
  return g::runner_state();
}

static bool png_is_letterboxed(const std::filesystem::path &path) {
  raylib::Image img = raylib::LoadImage(path.string().c_str());
  if (!img.data)
    return false;
  const bool size = img.width == 640 && img.height == 360;
  const auto bar = raylib::GetImageColor(img, 4, 180);
  const auto paddle = raylib::GetImageColor(img, 114, 180);
  const bool pixels = bar.r == 0 && bar.g == 0 && bar.b == 0 &&
                      paddle.r > 240 && paddle.g > 110 && paddle.g < 145;
  raylib::UnloadImage(img);
  return size && pixels;
}

int main() {
  const char *mode = std::getenv("AFTERHOURS_WINDOW_TEST");
  if (!mode) {
    std::printf("SKIP: set AFTERHOURS_WINDOW_TEST=hidden or visible for a "
                "real window\n");
    return 0;
  }
  const bool hidden_mode = std::string(mode) == "hidden";
  const char *keep = std::getenv("AFTERHOURS_UNIFIED_RUN_SHOTS");
  const auto dir = keep ? std::filesystem::path(keep)
                        : std::filesystem::temp_directory_path() / "afh-unified-run";
  std::filesystem::create_directories(dir);
  const auto shot = dir / (hidden_mode ? "window-hidden.png" : "window-visible.png");
  const auto screen = dir / "window-screen.png";
  std::filesystem::remove(shot);
  if (!hidden_mode)
    std::filesystem::remove(screen);

  const auto state = one_run(hidden_mode ? raylib::FLAG_WINDOW_HIDDEN : 0,
                             hidden_mode ? "hidden capture" : "visible present",
                             shot, hidden_mode ? std::filesystem::path{} : screen);
  if (hidden_mode) {
    check(state.frames == 12 && state.swaps == 0 && state.skipped_swaps == 12,
          "a hidden window renders every frame and swaps none of them");
    check(png_is_letterboxed(shot),
          "and its presented screenshot still has the bars and the frame");
  } else {
    check(state.frames == 12 && state.swaps == 12 && state.skipped_swaps == 0,
          "a visible window gets a letterbox blit and a swap every frame");
    check(png_is_letterboxed(shot),
          "its presented screenshot matches what it blitted");
    raylib::Image img = raylib::LoadImage(screen.string().c_str());
    check(img.data != nullptr && img.width >= 640, "the window kept a frame");
    if (img.data) {
      const int sx = img.width / 640, sy = img.height / 360;
      const auto bar = raylib::GetImageColor(img, 4 * sx, 180 * sy);
      const auto paddle = raylib::GetImageColor(img, 114 * sx, 180 * sy);
      std::printf("  framebuffer %dx%d, bar %d,%d,%d paddle %d,%d,%d\n",
                  img.width, img.height, bar.r, bar.g, bar.b, paddle.r,
                  paddle.g, paddle.b);
      check(bar.r == 0 && bar.g == 0 && bar.b == 0 && paddle.r > 240 &&
                paddle.g > 110 && paddle.g < 145,
            "the blit landed in the real window, bars and all");
      raylib::UnloadImage(img);
    }
  }
  std::printf("  screenshots: %s\n", dir.string().c_str());
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
