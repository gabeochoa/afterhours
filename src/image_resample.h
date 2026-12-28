#pragma once

// Area box filter, stored encoding, premultiplied alpha.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace afterhours::image_resample {

struct Size {
  int width = 0;
  int height = 0;
};

inline Size fit(int width, int height, int max_dimension) {
  if (width <= 0 || height <= 0)
    return {};
  if (max_dimension <= 0 || std::max(width, height) <= max_dimension)
    return {width, height};
  const double scale = static_cast<double>(max_dimension) /
                       static_cast<double>(std::max(width, height));
  const auto side = [&](int value) {
    return std::clamp(
        static_cast<int>(std::lround(static_cast<double>(value) * scale)), 1,
        max_dimension);
  };
  return {side(width), side(height)};
}

// Empty if not a downscale.
inline std::vector<std::uint8_t> downscale_rgba(const std::uint8_t *rgba,
                                                int width, int height,
                                                Size output) {
  if (!rgba || width <= 0 || height <= 0 || output.width <= 0 ||
      output.height <= 0 || output.width > width || output.height > height)
    return {};
  if (output.width == width && output.height == height)
    return {rgba, rgba + static_cast<std::size_t>(width) *
                              static_cast<std::size_t>(height) * 4};

  const auto byte = [](double value) {
    return static_cast<std::uint8_t>(
        std::clamp(std::lround(value), 0L, 255L));
  };
  std::vector<std::uint8_t> out(static_cast<std::size_t>(output.width) *
                                static_cast<std::size_t>(output.height) * 4);
  for (int y = 0; y < output.height; ++y) {
    const double y_begin =
        static_cast<double>(y) * height / output.height;
    const double y_end =
        static_cast<double>(y + 1) * height / output.height;
    for (int x = 0; x < output.width; ++x) {
      const double x_begin =
          static_cast<double>(x) * width / output.width;
      const double x_end =
          static_cast<double>(x + 1) * width / output.width;
      double area = 0.0, alpha = 0.0, colour[3] = {};
      for (int sy = static_cast<int>(std::floor(y_begin));
           sy < std::ceil(y_end); ++sy) {
        const double covered_y = std::min(y_end, sy + 1.0) -
                                 std::max(y_begin, static_cast<double>(sy));
        for (int sx = static_cast<int>(std::floor(x_begin));
             sx < std::ceil(x_end); ++sx) {
          const double weight =
              covered_y * (std::min(x_end, sx + 1.0) -
                           std::max(x_begin, static_cast<double>(sx)));
          const std::uint8_t *pixel =
              rgba + (static_cast<std::size_t>(sy) * width + sx) * 4;
          const double covered = weight * pixel[3];
          area += weight;
          alpha += covered;
          for (int c = 0; c < 3; ++c) colour[c] += covered * pixel[c];
        }
      }
      std::uint8_t *dst =
          out.data() + (static_cast<std::size_t>(y) * output.width + x) * 4;
      if (alpha > 0.0) {
        for (int c = 0; c < 3; ++c) dst[c] = byte(colour[c] / alpha);
        dst[3] = byte(alpha / area);
      }
    }
  }
  return out;
}

}
