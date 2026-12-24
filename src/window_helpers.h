#pragma once

// Window units, fit/centre/letterbox geometry (header-only, std only).

#include <algorithm>
#include <cmath>
#include <utility>

namespace afterhours::graphics {

// Clamp to the display, raised to the min (a min past the display wins).
inline std::pair<int, int> fit_window_size(int width, int height,
                                           int display_width,
                                           int display_height,
                                           int min_width = 0,
                                           int min_height = 0) {
  return {std::clamp(width, min_width, std::max(min_width, display_width)),
          std::clamp(height, min_height, std::max(min_height, display_height))};
}

// Centre in a display rect; oversized pins to the display origin.
inline std::pair<int, int> window_centre_position(int display_x,
                                                  int display_y, int display_w,
                                                  int display_h, int win_w,
                                                  int win_h) {
  return {display_x + std::max(0, (display_w - win_w) / 2),
          display_y + std::max(0, (display_h - win_h) / 2)};
}

// Fit the window to the display, then centre it there. Returns {size, pos}.
inline std::pair<std::pair<int, int>, std::pair<int, int>>
centre_window_on_display(int display_x, int display_y, int display_w,
                         int display_h, int win_w, int win_h, int min_w = 0,
                         int min_h = 0) {
  const auto size =
      fit_window_size(win_w, win_h, display_w, display_h, min_w, min_h);
  const auto pos = window_centre_position(display_x, display_y, display_w,
                                          display_h, size.first, size.second);
  return {size, pos};
}

// Largest content-aspect size fitting the window (letterbox/pillarbox).
inline std::pair<int, int> letterbox_content_size(int content_w, int content_h,
                                                  int window_w, int window_h) {
  if (content_w <= 0 || content_h <= 0 || window_w <= 0 || window_h <= 0)
    return {window_w, window_h};
  int dest_w = window_w;
  int dest_h =
      static_cast<int>(std::round((double)dest_w * content_h / content_w));
  if (dest_h > window_h) {
    dest_h = window_h;
    dest_w =
        static_cast<int>(std::round((double)dest_h * content_w / content_h));
  }
  return {dest_w, dest_h};
}

enum class SizeUnits { Logical, Pixels };

enum class WindowPlatform { MacOS, Windows, Linux, Web, Unknown };

inline constexpr WindowPlatform compiled_window_platform() {
#if defined(_WIN32)
  return WindowPlatform::Windows;
#elif defined(__EMSCRIPTEN__)
  return WindowPlatform::Web;
#elif defined(__APPLE__)
  return WindowPlatform::MacOS;
#elif defined(__linux__) || defined(__unix__)
  return WindowPlatform::Linux;
#else
  return WindowPlatform::Unknown;
#endif
}

// Backend units are GLFW screen coordinates: device pixels on Windows/X11,
// points on macOS, logical on Wayland. Monitor size is already in them.
struct WindowUnits {
  WindowPlatform platform = WindowPlatform::Unknown;
  float dpi_x = 1.f;
  float dpi_y = 1.f;
  // Framebuffer pixels per backend unit; 0 = platform default (1 on Windows).
  float framebuffer_x = 0.f;
  float framebuffer_y = 0.f;

  float scale_x() const { return dpi_x > 0.f ? dpi_x : 1.f; }
  float scale_y() const { return dpi_y > 0.f ? dpi_y : 1.f; }
  float pixels_per_backend_x() const {
    if (framebuffer_x > 0.f) return framebuffer_x;
    return platform == WindowPlatform::Windows ? 1.f : scale_x();
  }
  float pixels_per_backend_y() const {
    if (framebuffer_y > 0.f) return framebuffer_y;
    return platform == WindowPlatform::Windows ? 1.f : scale_y();
  }

  static int scaled(int value, float factor) {
    if (value <= 0) return value;
    return std::max(1, static_cast<int>(std::round(value * factor)));
  }

  std::pair<int, int> to_backend(int width, int height, SizeUnits units) const {
    const float fx = units == SizeUnits::Logical
                         ? scale_x() / pixels_per_backend_x()
                         : 1.f / pixels_per_backend_x();
    const float fy = units == SizeUnits::Logical
                         ? scale_y() / pixels_per_backend_y()
                         : 1.f / pixels_per_backend_y();
    return {scaled(width, fx), scaled(height, fy)};
  }

  std::pair<int, int> from_backend(int width, int height,
                                   SizeUnits units) const {
    const float fx = units == SizeUnits::Logical
                         ? pixels_per_backend_x() / scale_x()
                         : pixels_per_backend_x();
    const float fy = units == SizeUnits::Logical
                         ? pixels_per_backend_y() / scale_y()
                         : pixels_per_backend_y();
    return {scaled(width, fx), scaled(height, fy)};
  }
};

struct DisplayRect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

struct WindowPlacement {
  std::pair<int, int> size{};
  std::pair<int, int> position{};
  bool fitted = false;
};

// Margins are totals, not per side; a minimum bigger than the display wins.
inline WindowPlacement fit_window_to_display(int width, int height,
                                             DisplayRect display,
                                             int min_width = 0,
                                             int min_height = 0,
                                             int margin_x = 0,
                                             int margin_y = 0) {
  WindowPlacement out{{width, height}, {display.x, display.y}, false};
  if (width <= 0 || height <= 0 || display.width <= 0 || display.height <= 0)
    return out;
  const int usable_w =
      std::max(1, display.width - std::clamp(margin_x, 0, display.width - 1));
  const int usable_h = std::max(
      1, display.height - std::clamp(margin_y, 0, display.height - 1));
  if (width > usable_w || height > usable_h) {
    const double scale =
        std::min(static_cast<double>(usable_w) / width,
                 static_cast<double>(usable_h) / height);
    out.size = {std::max(1, static_cast<int>(std::round(width * scale))),
                std::max(1, static_cast<int>(std::round(height * scale)))};
    out.fitted = true;
  }
  out.size.first = std::max(out.size.first, min_width);
  out.size.second = std::max(out.size.second, min_height);
  out.fitted = out.fitted || out.size != std::pair{width, height};
  out.position = window_centre_position(display.x, display.y, display.width,
                                        display.height, out.size.first,
                                        out.size.second);
  return out;
}

} // namespace afterhours::graphics
