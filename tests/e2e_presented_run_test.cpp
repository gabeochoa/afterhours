#include <afterhours/src/plugins/e2e_testing/app.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

using namespace afterhours;
using namespace afterhours::testing;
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

int main() {
  const char *keep = std::getenv("AFTERHOURS_UNIFIED_RUN_SHOTS");
  const auto dir = keep ? std::filesystem::path(keep)
                        : std::filesystem::temp_directory_path() / "afh-unified-run";
  std::filesystem::create_directories(dir);
  const auto script = dir / "presented.e2e";
  const auto shot = dir / "e2e-letterboxed.png";
  std::filesystem::remove(shot);
  {
    std::ofstream(script) << "wait_frames 2\nresize 400 400\nwait_frames "
                             "2\nexpect_window_size 400 400\n"
                             "screenshot e2e-letterboxed\n";
  }

  int frames = 0;
  // The singleton layout reads, as every game with a window manager has.
  auto &singletons = EntityHelper::createEntity();
  window_manager::add_singleton_components(
      singletons, window_manager::Resolution{320, 240}, 60,
      {{640, 360}, {400, 400}, {1280, 720}});
  EntityHelper::merge_entity_arrays();
  window_manager::Resolution layout{};
  g::RunConfig run;
  run.present = g::PresentMode::Letterbox;
  run.width = 640;
  run.height = 360;
  run.logical_width = 320;
  run.logical_height = 240;
  run.title = "e2e presented run test";
  run.frame = [&] {
    frames++;
    window_manager::CollectCurrentResolution{}.for_each_with(
        singletons,
        singletons.get<window_manager::ProvidesCurrentResolution>(), 0.f);
    layout = singletons.get<window_manager::ProvidesCurrentResolution>()
                 .current_resolution;
    g::clear_background(Color{24, 90, 60, 255});
    draw_rectangle(RectangleType{157, 0, 6, 240}, Color{240, 240, 230, 255});
    draw_rectangle(RectangleType{16, 80, 14, 80}, Color{255, 128, 0, 255});
    draw_rectangle(RectangleType{276, 16, 28, 28}, Color{40, 90, 255, 255});
  };

  std::string path = script.string();
  std::string shot_dir = "--screenshot-dir=" + dir.string();
  char a0[] = "game", a1[] = "--test-script", a3[] = "--headless";
  char *argv[] = {a0, a1, path.data(), a3, shot_dir.data()};
  auto app = E2EApp::attach(run, 5, argv);
  check(app != nullptr, "attach wrapped the script");
  check(run.display == g::DisplayMode::Headless &&
            run.present == g::PresentMode::Letterbox,
        "--headless reaches the loop and the loop still presents");
  check(app && !app->screenshot_source,
        "the game supplied no screenshot source");
  g::run(run);

  const auto state = g::runner_state();
  check(frames >= 2, "the loop drove the game for the script");
  check(app && app->exit_code == 0, "the script passed");
  check(state.screenshots == 1 && state.screenshots_failed == 0,
        "the loop wrote the script's screenshot");
  check(app && app->pending_screenshot.empty(),
        "and nothing stayed pending for a frame that never comes");

  raylib::Image img = raylib::LoadImage(shot.string().c_str());
  check(state.window_width == 400 && state.logical_width == 320,
        "the script's resize moved the window and left the canvas");
  check(layout.width == 320 && layout.height == 240,
        "and the resolution singleton layout reads stayed the canvas");
  check(img.data != nullptr && img.width == 400 && img.height == 400,
        "the PNG is the presented window, not the 320x240 canvas");
  if (img.data) {
    const auto bar = raylib::GetImageColor(img, 200, 4);
    const auto paddle = raylib::GetImageColor(img, 29, 200);
    const auto line = raylib::GetImageColor(img, 200, 200);
    check(bar.r == 0 && bar.g == 0 && bar.b == 0,
          "the letterbox bar is in the script's screenshot");
    check(paddle.r > 240 && paddle.g > 110 && paddle.g < 145 &&
              line.r > 220,
          "and so is the frame the game drew");
    raylib::UnloadImage(img);
  }
  std::filesystem::remove(script);
  std::printf("  screenshots: %s\n", dir.string().c_str());
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
