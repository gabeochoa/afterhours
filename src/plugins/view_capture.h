#pragma once

// Capture a view between frames: texture mode doesn't restore the bound
// target, so a mid-frame capture would lose the rest of the frame.

#include "../capture_async.h"
#include "../image.h"
#include "render_view.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <optional>
#include <utility>

namespace afterhours {

// The callback draws in target pixels; nothing where a backend can't read back.
inline std::optional<Image> capture_view(int width, int height,
                                         const std::function<void()> &draw,
                                         Color clear = Color{0, 0, 0, 0},
                                         ImageLimits limits = {}) {
  if (!draw || width <= 0 || height <= 0 || width > limits.max_dimension ||
      height > limits.max_dimension ||
      static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4 >
          limits.max_bytes) {
    log_warn("capture_view: {}x{} is not a capture this will make", width,
             height);
    return std::nullopt;
  }
  RenderTarget target;
  target.ensure(width, height);
  if (!target.valid()) return std::nullopt;
  {
    RenderTarget::Scope scope(target);
    graphics::clear_background(clear);
    draw();
  }
  auto shot = capture_render_texture_rgba(target.rt);
  if (!shot) return std::nullopt;
  return Image{shot->width, shot->height, std::move(shot->pixels)};
}

inline std::optional<Image>
capture_view(const RenderView &view,
             const std::function<void(const RenderView &)> &draw,
             Color clear = Color{0, 0, 0, 0}, ImageLimits limits = {}) {
  if (!draw) return std::nullopt;
  return capture_view(view.target_w, view.target_h,
                      [&] { draw(view); }, clear, limits);
}

// Aspect kept, never enlarged; alpha-weighted so transparent edges stay clean.
inline std::optional<Image> thumbnail(const Image &image, int max_width,
                                      int max_height) {
  if (!image_valid(image) || max_width <= 0 || max_height <= 0)
    return std::nullopt;
  const double scale = std::min({1.0, double(max_width) / image.width,
                                 double(max_height) / image.height});
  const int width = std::max(1, int(std::round(image.width * scale)));
  const int height = std::max(1, int(std::round(image.height * scale)));
  if (width == image.width && height == image.height) return image;
  auto out = make_image(width, height, Color{0, 0, 0, 0});
  if (!out) return std::nullopt;
  for (int y = 0; y < height; ++y) {
    const int y0 = y * image.height / height;
    const int y1 = std::max(y0 + 1, (y + 1) * image.height / height);
    for (int x = 0; x < width; ++x) {
      const int x0 = x * image.width / width;
      const int x1 = std::max(x0 + 1, (x + 1) * image.width / width);
      double r = 0, g = 0, b = 0, a = 0;
      for (int sy = y0; sy < y1; ++sy)
        for (int sx = x0; sx < x1; ++sx) {
          const Color p = image.pixel(sx, sy);
          const double w = p.a / 255.0;
          r += p.r * w;
          g += p.g * w;
          b += p.b * w;
          a += p.a;
        }
      const double count = double(x1 - x0) * double(y1 - y0);
      const double alpha = a / count;
      const double weight = a / 255.0;
      auto channel = [&](double v) {
        return static_cast<std::uint8_t>(
            weight > 0 ? std::clamp(std::round(v / weight), 0.0, 255.0) : 0);
      };
      draw_pixel(*out, x, y,
                 Color{channel(r), channel(g), channel(b),
                       static_cast<std::uint8_t>(std::round(alpha))});
    }
  }
  return out;
}

// Pixels move to the worker, which touches no GPU. Parents are made.
inline capture_async::SaveJob
save_image_async(Image image, std::filesystem::path path) {
  std::error_code ec;
  if (path.has_parent_path())
    std::filesystem::create_directories(path.parent_path(), ec);
  return capture_async::save_async(
      RGBACapture{image.width, image.height, std::move(image.rgba)},
      std::move(path));
}

} // namespace afterhours
