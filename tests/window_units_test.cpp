#define AFTER_HOURS_USE_NONE 1

#include <afterhours/src/plugins/window_manager.h>

#include <cstdio>
#include <string>

using namespace afterhours;
using graphics::DisplayRect;
using graphics::SizeUnits;
using graphics::WindowPlatform;
using graphics::WindowUnits;
using Resolution = window_manager::Resolution;

static int run_count = 0, passed = 0;
static void check(bool c, const std::string &what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static Resolution backend(Resolution s, SizeUnits u, WindowUnits m) {
  return window_manager::to_backend_size(s, u, m);
}

int main() {
  const WindowUnits mac{WindowPlatform::MacOS, 2.f, 2.f};
  const WindowUnits win{WindowPlatform::Windows, 1.5f, 1.5f};
  const WindowUnits linux{WindowPlatform::Linux, 2.f, 2.f, 2.f, 2.f}; // Wayland
  const WindowUnits x11{WindowPlatform::Linux, 2.f, 2.f, 1.f, 1.f};
  const WindowUnits web{WindowPlatform::Web, 2.f, 2.f};

  check(backend({1280, 720}, SizeUnits::Logical, mac) == Resolution{1280, 720},
        "macOS logical is points");
  check(backend({2560, 1440}, SizeUnits::Pixels, mac) == Resolution{1280, 720},
        "macOS pixels divide by the backing scale");
  check(mac.monitor_size_to_backend(1512, 982) == std::pair{1512, 982},
        "the macOS monitor is already points, not half of itself");

  check(backend({1280, 720}, SizeUnits::Logical, win) == Resolution{1920, 1080},
        "Windows logical scales to device pixels");
  check(backend({2560, 1440}, SizeUnits::Pixels, win) == Resolution{2560, 1440},
        "a literal 2560x1440 picker choice is not 3840x2160 at 150%");
  check(win.monitor_size_to_backend(3840, 2160) == std::pair{3840, 2160},
        "Windows monitor is device pixels");
  check(window_manager::from_backend_size({3840, 2160}, SizeUnits::Logical,
                                          win) == Resolution{2560, 1440},
        "and reads back as the logical size a picker may offer");

  check(backend({1280, 720}, SizeUnits::Logical, linux) ==
            Resolution{1280, 720},
        "Linux window size is screen coordinates");
  check(linux.monitor_size_to_backend(1920, 1080) == std::pair{1920, 1080},
        "and GLFW's video mode is in those same screen coordinates");
  check(backend({1280, 720}, SizeUnits::Logical, x11) ==
            Resolution{2560, 1440},
        "X11 screen coordinates are pixels, so logical scales like Windows");
  check(backend({2560, 1440}, SizeUnits::Pixels, x11) ==
            Resolution{2560, 1440},
        "which the measured framebuffer ratio tells apart from Wayland");
  check(web.monitor_size_to_backend(1512, 982) == std::pair{1512, 982},
        "web monitor is CSS pixels");
  check(backend({0, 0}, SizeUnits::Pixels, mac) == Resolution{0, 0},
        "empty stays empty rather than becoming one pixel");

  // Oversized literal pixels on a scaled Windows monitor: margins are
  // logical, so 24x48 becomes 36x72 device pixels, and aspect survives.
  const auto fitted = window_manager::plan_window_size(
      {.size = {3840, 2160}, .units = SizeUnits::Pixels},
      DisplayRect{0, 0, 2560, 1440}, win);
  check(fitted.backend_size == Resolution{2432, 1368} && fitted.fitted,
        "oversized request shrinks to the usable monitor, aspect intact");
  check(fitted.position == std::pair{64, 36}, "and centres there");
  check(fitted.pixel_size == fitted.backend_size &&
            fitted.logical_size == Resolution{1621, 912},
        "the placement says all three sizes out loud");

  const auto second = window_manager::plan_window_size(
      {.size = {1280, 720}}, DisplayRect{-1920, 0, 1920, 1080}, linux);
  check(second.position == std::pair{-1600, 180} && !second.fitted,
        "a display left of the primary keeps its negative origin");

  const auto floored = window_manager::plan_window_size(
      {.size = {320, 180}, .minimum = {960, 540}},
      DisplayRect{0, 0, 800, 480}, mac);
  check(floored.backend_size == Resolution{960, 540} &&
            floored.position == std::pair{0, 0},
        "the minimum wins on a display smaller than it");

  const auto exact = window_manager::plan_window_size(
      {.size = {3000, 1000}, .fit = false}, DisplayRect{10, 20, 1920, 1080},
      mac);
  check(exact.backend_size == Resolution{3000, 1000} &&
            exact.position == std::pair{10, 60},
        "unfitted keeps its size and pins the oversized axis");

  window_manager::stored_minimum = std::pair{Resolution{960, 540},
                                              SizeUnits::Logical};
  const auto remembered =
      window_manager::plan_window_size({.size = {640, 360}},
                                       DisplayRect{0, 0, 1920, 1080}, mac);
  check(remembered.backend_size == Resolution{960, 540},
        "the drag-resize floor also floors programmatic requests");
  window_manager::stored_minimum.reset();

  window_manager::request_size(800, 600);
  window_manager::request_size(1024, 768, SizeUnits::Pixels);
  check(window_manager::pending_window_request &&
            window_manager::pending_window_request->size ==
                Resolution{1024, 768},
        "only the latest deferred request is waiting");
  check(!window_manager::apply_pending_window_resize() &&
            !window_manager::pending_window_request,
        "with no window it applies nothing and does not stay queued");
  check(!window_manager::window_placement_available() &&
            !window_manager::center_on_monitor() &&
            !window_manager::window_center_error(),
        "headless placement says unavailable");

  std::printf("window_units_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}
