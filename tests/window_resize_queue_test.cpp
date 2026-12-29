#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/window_manager.h>

#include <climits>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace g = afterhours::graphics;
using namespace afterhours;

static int run = 0, passed = 0;
static void check(bool ok, const char *what) {
  ++run;
  if (ok) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what);
}
static void paint(const char *label) {
  const int w = g::get_screen_width(), h = g::get_screen_height();
  g::clear_background(Color{18, 22, 30, 255});
  draw_rectangle_rounded(RectangleType{24, 24, w - 48.f, h - 48.f}, 0.08f, 8,
                         Color{38, 62, 84, 255});
  draw_text("Settings", 48, 48, 32, Color{235, 240, 248, 255});
  draw_text(label, 48, 104, 22, Color{245, 178, 64, 255});
  draw_text((std::to_string(w) + " x " + std::to_string(h)).c_str(), 48, 148,
            28, Color{235, 240, 248, 255});
  draw_rectangle_rounded(RectangleType{48, h - 84.f, 220, 44}, 0.4f, 8,
                         Color{64, 160, 150, 255});
  draw_text("Resolution", 72, h - 72, 22, Color{10, 18, 24, 255});
}
static void write_shot(const char *name) {
  const char *dir = std::getenv("SHOT_DIR");
  if (!dir) return;
  auto shot = capture_render_texture_rgba(g::get_render_texture());
  if (!shot) return;
  std::filesystem::create_directories(dir);
  raylib::Image img{shot->pixels.data(), shot->width, shot->height, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(
      img, (std::filesystem::path(dir) / name).string().c_str());
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 480;
  cfg.height = 300;
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  check(!g::window_resize_pending(), "nothing pending at rest");
  g::begin_frame();
  paint("before: the settings action has not run");
  const unsigned int first_target = g::get_render_texture().id;
  window_manager::set_window_size(720, 420);
  check(g::window_resize_pending(), "a mid-pass request queues");
  check(g::get_screen_width() == 480 && g::get_render_texture().id == first_target,
        "and the pass it was asked in keeps its target and size");
  paint("asked mid-pass; still the old size");
  g::end_frame();
  write_shot("puzzle-window-resize-before.png");
  check(g::get_screen_width() == 480, "ending the pass is not applying it");

  g::begin_frame();
  check(!g::window_resize_pending(), "the next frame applies it");
  check(g::get_screen_width() == 720 && g::get_screen_height() == 420,
        "logical size is the requested one");
  check(g::get_render_texture().texture.width == 720,
        "the headless target really resized");
  paint("applied between passes");
  g::end_frame();
  write_shot("puzzle-window-resize-after.png");
  const unsigned int resized = g::get_render_texture().id;

  g::set_window_size(500, 320);
  g::set_window_size(640, 380);
  g::set_window_size(0, 380);
  g::set_window_size(-4, 380);
  g::set_window_size(INT_MAX, INT_MAX);
  g::begin_frame();
  check(g::get_screen_width() == 640 && g::get_screen_height() == 380,
        "requests coalesce to the latest sane one");
  g::end_frame();

  const unsigned int current = g::get_render_texture().id;
  check(current != resized, "a real resize replaced the target");
  g::set_window_size(800, 500);
  g::set_window_size(640, 380);
  g::begin_frame();
  check(g::get_render_texture().id == current,
        "asking back to the current size allocates nothing");
  g::end_frame();

  g::set_window_min_size(700, 400);
  g::set_window_size(320, 200);
  g::begin_frame();
  check(g::get_screen_width() == 700 && g::get_screen_height() == 400,
        "the headless minimum clamps, as sokol's does");
  g::end_frame();

  g::set_window_size(760, 440);
  g::shutdown();
  check(!g::window_resize_pending(), "shutdown drops a pending resize");
  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
