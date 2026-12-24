// sokol_unified_run_test.cpp
// The letterboxed loop on sokol's headless Metal device, which is also the
// first presented capture this backend has had: capture_presented_frame
// wasn't registered, so it answered false however good the texture was.
//
// One run only, because the Metal backend refuses a second graphics session
// in a process. The overlay toggles mid-run and the resize rides the same
// loop, so nothing here needs another session.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/window_manager.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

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
  int w = 0, h = 0;
  std::vector<unsigned char> px;
  explicit Png(const std::filesystem::path &path) {
    int channels = 0;
    unsigned char *data =
        stbi_load(path.string().c_str(), &w, &h, &channels, 4);
    if (data) {
      px.assign(data, data + static_cast<size_t>(w) * h * 4);
      stbi_image_free(data);
    }
  }
  bool ok() const { return !px.empty(); }
  bool is(int x, int y, int r, int gg, int b, int tol = 6) const {
    if (!ok() || x < 0 || y < 0 || x >= w || y >= h)
      return false;
    const unsigned char *c = &px[(static_cast<size_t>(y) * w + x) * 4];
    if (std::abs(c[0] - r) > tol || std::abs(c[1] - gg) > tol ||
        std::abs(c[2] - b) > tol)
      std::printf("    at %d,%d got %d,%d,%d want %d,%d,%d\n", x, y, c[0],
                  c[1], c[2], r, gg, b);
    return std::abs(c[0] - r) <= tol && std::abs(c[1] - gg) <= tol &&
           std::abs(c[2] - b) <= tol;
  }
};

int main() {
  // Minimising is an event on sokol and there is no poll, so the events have
  // to be the answer. They weren't: only a mobile SUSPENDED counted.
  sapp_event iconified{};
  iconified.type = SAPP_EVENTTYPE_ICONIFIED;
  g::metal_detail::sokol_event_cb(&iconified);
  check(g::is_window_hidden(), "a minimised window reports hidden");
  sapp_event restored{};
  restored.type = SAPP_EVENTTYPE_RESTORED;
  g::metal_detail::sokol_event_cb(&restored);
  check(!g::is_window_hidden(), "and a restored one doesn't");

  const char *keep = std::getenv("AFTERHOURS_UNIFIED_RUN_SHOTS");
  const auto dir = keep ? std::filesystem::path(keep)
                        : std::filesystem::temp_directory_path() / "afh-unified-run";
  std::filesystem::create_directories(dir);
  const auto shot = dir / "sokol-letterboxed-fps.png";
  const auto resized = dir / "sokol-letterboxed-resized.png";
  std::filesystem::remove(shot);
  std::filesystem::remove(resized);

  int inits = 0, frames = 0, cleanups = 0;
  bool texture_in_init = false;
  window_manager::Resolution reported{};
  RectangleType mapped_dest{};

  g::RunConfig run;
  run.display = g::DisplayMode::Headless;
  run.present = g::PresentMode::Letterbox;
  run.width = 640;
  run.height = 360;
  run.logical_width = 320;
  run.logical_height = 240;
  run.title = "sokol unified run test";
  run.fps_overlay = true;
  run.max_frames = 4;
  run.init = [&] {
    inits++;
    texture_in_init = g::get_render_texture().color_img_id != 0 &&
                      g::get_render_texture().width == 320 &&
                      g::get_render_texture().height == 240;
    // Sokol text needs a font the game loaded, so the panel gets one here
    // the way a game would give it one.
    afterhours::load_font_from_file(
        AFTERHOURS_TEST_FIXTURES "/AtkinsonHyperlegible-Regular.ttf");
  };
  run.frame = [&] {
    frames++;
    const int w = g::runner_state().logical_width;
    const int h = g::runner_state().logical_height;
    g::clear_background(Color{24, 90, 60, 255});
    draw_rectangle(RectangleType{float(w / 2 - 3), 0, 6, float(h)},
                   Color{240, 240, 230, 255});
    draw_rectangle(RectangleType{16, float(h / 2 - 40), 14, 80},
                   Color{255, 128, 0, 255});
    draw_rectangle(RectangleType{float(w - 44), 16, 28, 28},
                   Color{40, 90, 255, 255});
    if (frames == 1) {
      reported = window_manager::fetch_current_resolution();
      mapped_dest = window_manager::content_viewport(640, 360).dest;
      g::request_presented_screenshot(shot);
    }
    if (frames == 2)
      g::request_run_resize(400, 400, 400, 200);
    if (frames == 3)
      g::request_presented_screenshot(resized);
  };
  run.cleanup = [&] { cleanups++; };
  g::run(run);

  const auto state = g::runner_state();
  if (inits == 0) {
    std::printf("SKIP: headless Metal init failed (no GPU available)\n");
    return failures == 0 ? 0 : 1;
  }
  check(inits == 1 && frames == 4 && cleanups == 1,
        "init and cleanup run once, max_frames stops the loop at four");
  check(texture_in_init, "the loop's render texture is ready in init");
  check(reported.width == 320 && reported.height == 240,
        "the window manager reports the canvas");
  check(mapped_dest.x == 80.f && mapped_dest.width == 480.f &&
            mapped_dest.height == 360.f,
        "the viewport is the dest the loop presents into");
  check(state.screenshots == 2 && state.screenshots_failed == 0,
        "sokol wrote both presented screenshots");
  check(state.swaps == 0 && state.window_width == 400 &&
            state.logical_width == 400 && state.logical_height == 200,
        "headless swaps nothing, and the resize landed");

  Png a(shot), c(resized);
  check(a.ok() && a.w == 640 && a.h == 360,
        "the presented PNG is window size, not canvas size");
  check(a.is(4, 180, 0, 0, 0) && a.is(76, 180, 0, 0, 0) &&
            a.is(636, 180, 0, 0, 0),
        "both pillarbox bars are black, right up to the dest");
  check(a.is(114, 180, 255, 128, 0) && a.is(320, 180, 240, 240, 230) &&
            a.is(515, 45, 40, 90, 255),
        "paddle, centre line and corner landed through the letterbox");
  check(a.is(100, 20, 16, 18, 22, 12), "the FPS panel is drawn");
  check(c.ok() && c.w == 400 && c.h == 400 && c.is(200, 4, 0, 0, 0) &&
            c.is(200, 200, 240, 240, 230) && c.is(23, 200, 255, 128, 0),
        "the resize moved the bars to the top and bottom");

  std::printf("  screenshots: %s\n", dir.string().c_str());
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
