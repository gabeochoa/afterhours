// unified_run_test.cpp
// graphics::run() owning init, the render texture and the letterbox, on
// raylib's headless GL. The game below draws a canvas and nothing else: it
// never calls init, begin_frame, present or capture, and the PNGs it asks
// the loop for are what the pixels here come out of.

#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/window_manager.h>

#include <cmath>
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

struct Png {
  raylib::Image img{};
  explicit Png(const std::filesystem::path &path)
      : img(raylib::LoadImage(path.string().c_str())) {}
  ~Png() {
    if (img.data)
      raylib::UnloadImage(img);
  }
  bool ok() const { return img.data != nullptr; }
  bool is(int x, int y, int r, int gg, int b, int tol = 4) const {
    if (!ok() || x < 0 || y < 0 || x >= img.width || y >= img.height)
      return false;
    const auto c = raylib::GetImageColor(img, x, y);
    return std::abs(c.r - r) <= tol && std::abs(c.g - gg) <= tol &&
           std::abs(c.b - b) <= tol;
  }
  int differing_pixels(const Png &other, RectangleType area) const {
    int n = 0;
    for (int y = int(area.y); y < int(area.y + area.height); y++)
      for (int x = int(area.x); x < int(area.x + area.width); x++) {
        const auto a = raylib::GetImageColor(img, x, y);
        const auto b = raylib::GetImageColor(other.img, x, y);
        if (a.r != b.r || a.g != b.g || a.b != b.b)
          n++;
      }
    return n;
  }
};

int main() {
  // Defaults first: nobody gets a render texture they didn't ask for.
  const g::RunConfig defaults;
  check(defaults.present == g::PresentMode::Manual,
        "run() still presents nothing by default");
  check(defaults.max_frames == 0 && !defaults.fps_overlay &&
            defaults.canvas_width() == 1280 && defaults.canvas_height() == 720,
        "the new fields default to the old behaviour");
  check(!g::request_presented_screenshot("nowhere.png") &&
            !g::request_run_resize(10, 10) && !g::set_fps_overlay(true),
        "runner requests refuse when no loop owns presentation");

  g::RunConfig bridge;
  bridge.display = g::DisplayMode::Headless;
  bridge.width = 640;
  bridge.height = 360;
  bridge.logical_width = 320;
  bridge.logical_height = 240;
  bridge.title = "unified";
  bridge.target_fps = 30;
  bridge.capture_scale = 3;
  const g::Config cfg = bridge.graphics_config();
  check(cfg.width == 640 && cfg.canvas_width() == 320 &&
            cfg.canvas_height() == 240 && cfg.title == "unified" &&
            cfg.target_fps == 30 && cfg.hidpi && cfg.hidpi_scale == 3,
        "graphics_config carries window, canvas and capture scale into Config");

  // The PNGs land beside the binary when asked, so a person can look at the
  // same pixels the checks do.
  const char *keep = std::getenv("AFTERHOURS_UNIFIED_RUN_SHOTS");
  const auto dir = keep ? std::filesystem::path(keep)
                        : std::filesystem::temp_directory_path() / "afh-unified-run";
  std::filesystem::create_directories(dir);
  const auto plain = dir / "letterboxed.png";
  const auto overlay = dir / "letterboxed-fps.png";
  const auto resized = dir / "letterboxed-resized.png";
  for (const auto &path : {plain, overlay, resized})
    std::filesystem::remove(path);

  int inits = 0, frames = 0, cleanups = 0;
  bool texture_in_init = false, screenshot_taken = false;
  bool second_screenshot_refused = false, resize_taken = false;
  RectangleType mapped_dest{};
  Vector2Type mapped_centre{};
  window_manager::Resolution reported{};
  int screen_w = 0, texture_w = 0, texture_h = 0;

  g::RunConfig run;
  run.display = g::DisplayMode::Headless;
  run.present = g::PresentMode::Letterbox;
  run.width = 640;           // 16:9 window
  run.height = 360;
  run.logical_width = 320;   // 4:3 canvas, so the bars go on the sides
  run.logical_height = 240;
  run.title = "unified run test";
  run.max_frames = 5;
  run.capture_scale = 2; // the canvas supersamples, drawing stays logical
  run.init = [&] {
    inits++;
    texture_in_init = g::get_render_texture().id != 0 && g::is_headless();
    texture_w = g::get_render_texture().texture.width;
    texture_h = g::get_render_texture().texture.height;
  };
  run.frame = [&] {
    frames++;
    // A pong-ish canvas: green field, white centre line, orange paddle on
    // the left and a blue block in the far corner, all in logical
    // coordinates the game never has to scale.
    const int w = g::runner_state().logical_width;
    const int h = g::runner_state().logical_height;
    g::clear_background(Color{24, 90, 60, 255});
    draw_rectangle(RectangleType{float(w / 2 - 3), 0, 6, float(h)},
                   Color{240, 240, 230, 255});
    draw_rectangle(RectangleType{16, float(h / 2 - 40), 14, 80},
                   Color{255, 128, 0, 255});
    draw_rectangle(RectangleType{float(w - 44), 16, 28, 28},
                   Color{40, 90, 255, 255});
    draw_rectangle(RectangleType{float(w / 2 + 40), float(h - 60), 18, 18},
                   Color{255, 220, 60, 255});

    if (frames == 1) {
      screen_w = g::get_screen_width();
      reported = window_manager::fetch_current_resolution();
      const auto vp = window_manager::content_viewport(640, 360);
      mapped_dest = vp.dest;
      // The centre of the window is the centre of the canvas, bars or not.
      mapped_centre = window_manager::window_to_content({320, 180}, 640, 360);
      screenshot_taken = g::request_presented_screenshot(plain);
      second_screenshot_refused =
          !g::request_presented_screenshot(dir / "dropped.png");
    }
    if (frames == 2) {
      g::set_fps_overlay(true);
      g::request_presented_screenshot(overlay);
    }
    if (frames == 3)
      // A taller window and a wider canvas at once, so the bars move from
      // the sides to the top and bottom.
      resize_taken = g::request_run_resize(400, 400, 400, 200);
    if (frames == 4)
      g::request_presented_screenshot(resized);
  };
  run.cleanup = [&] { cleanups++; };
  g::run(run);

  const auto state = g::runner_state();
  check(inits == 1 && frames == 5 && cleanups == 1,
        "init and cleanup run once, max_frames stops the loop at five");
  check(texture_in_init && texture_w == 640 && texture_h == 480,
        "the loop brought up headless GL and a supersampled 320x240 canvas");
  check(screen_w == 320, "headless drawing coordinates are the canvas");
  check(reported.width == 320 && reported.height == 240,
        "the window manager reports the canvas, not a 16:9 fit of the window");
  check(mapped_dest.x == 80.f && mapped_dest.y == 0.f &&
            mapped_dest.width == 480.f && mapped_dest.height == 360.f,
        "the viewport is the dest the blit uses");
  check(std::abs(mapped_centre.x - 160.f) < 1.f &&
            std::abs(mapped_centre.y - 120.f) < 1.f,
        "the mouse maps through that viewport");
  check(screenshot_taken && second_screenshot_refused && resize_taken,
        "one screenshot a frame, and a resize the loop accepted");
  check(!state.active && state.frames == 5 && state.screenshots == 3 &&
            state.screenshots_failed == 0,
        "the loop wrote all three presented screenshots itself");
  check(state.swaps == 0 && state.skipped_swaps == 0,
        "headless swaps nothing, and doesn't claim to");
  check(state.window_width == 400 && state.logical_width == 400 &&
            state.logical_height == 200,
        "the resize moved the window and the canvas");
  check(!g::is_headless() && g::get_render_texture().id == 0,
        "run shut the backend down again");

  Png a(plain), b(overlay), c(resized);
  check(a.ok() && a.img.width == 640 && a.img.height == 360,
        "the presented PNG is window size, not canvas size");
  check(a.is(4, 180, 0, 0, 0) && a.is(76, 180, 0, 0, 0) &&
            a.is(636, 180, 0, 0, 0),
        "both pillarbox bars are black, right up to the dest");
  check(a.is(84, 180, 24, 90, 60), "the field starts where the dest does");
  // Canvas (23,120) is the paddle; 80 + 23*1.5 = 114.
  check(a.is(114, 180, 255, 128, 0), "the paddle landed through the letterbox");
  check(a.is(320, 180, 240, 240, 230), "the centre line is centred");
  // Canvas (290,30) -> (515,45); canvas (209,189) -> (393,283).
  check(a.is(515, 45, 40, 90, 255) && a.is(393, 283, 255, 220, 60),
        "corner and ball keep their places, so nothing is flipped");

  check(b.ok() && b.img.width == 640 && b.img.height == 360,
        "the overlay frame is the same window");
  const int panel_pixels = b.differing_pixels(a, {80, 0, 180, 70});
  const int rest_pixels = b.differing_pixels(a, {80, 100, 480, 260});
  std::printf("  fps panel changed %d pixels, the rest of the canvas %d\n",
              panel_pixels, rest_pixels);
  check(panel_pixels > 3000, "the FPS panel is really drawn");
  check(b.is(100, 20, 16, 18, 22, 12), "and it's the panel, not stray pixels");
  check(rest_pixels == 0, "nothing else in the frame moved");
  check(state.fps > 59.f && state.fps < 61.f,
        "headless reports the simulated 60fps the game was handed");

  check(c.ok() && c.img.width == 400 && c.img.height == 400,
        "the resized PNG is the new window size");
  check(c.is(200, 4, 0, 0, 0) && c.is(200, 96, 0, 0, 0) &&
            c.is(200, 396, 0, 0, 0),
        "the bars moved to the top and bottom");
  check(c.is(200, 200, 240, 240, 230) && c.is(23, 200, 255, 128, 0),
        "the wider canvas fills the width and keeps its centre");

  std::printf("  screenshots: %s\n", dir.string().c_str());
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
