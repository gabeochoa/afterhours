#pragma once

// Box filter: every source pixel weighted by covered area, in stored
// encoding (as the GPU sampler filters), alpha premultiplied so
// transparent RGB cannot halo. Backend-free; image.h sits above loaders.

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

// Aspect-preserving ceiling; <=0 is no cap, never an upscale.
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

namespace detail {

struct Span {
  int first = 0;
  std::vector<double> weights;
};

inline std::vector<Span> spans(int source, int output) {
  std::vector<Span> out;
  out.reserve(static_cast<std::size_t>(output));
  for (int i = 0; i < output; ++i) {
    const double begin =
        static_cast<double>(i) * source / static_cast<double>(output);
    const double end =
        static_cast<double>(i + 1) * source / static_cast<double>(output);
    Span span;
    span.first = static_cast<int>(std::floor(begin));
    const int last =
        std::min(source - 1, static_cast<int>(std::ceil(end)) - 1);
    for (int s = span.first; s <= last; ++s) {
      const double covered = std::min(end, static_cast<double>(s + 1)) -
                             std::max(begin, static_cast<double>(s));
      if (covered > 0.0)
        span.weights.push_back(covered);
    }
    out.push_back(std::move(span));
  }
  return out;
}

inline std::uint8_t byte(double value) {
  return static_cast<std::uint8_t>(
      std::clamp(std::lround(value), 0L, 255L));
}

} // namespace detail

// Empty if not a downscale; fit() callers never see one.
inline std::vector<std::uint8_t> downscale_rgba(const std::uint8_t *rgba,
                                                int width, int height,
                                                Size output) {
  if (!rgba || width <= 0 || height <= 0 || output.width <= 0 ||
      output.height <= 0 || output.width > width || output.height > height)
    return {};
  if (output.width == width && output.height == height)
    return {rgba, rgba + static_cast<std::size_t>(width) *
                              static_cast<std::size_t>(height) * 4};

  const std::vector<detail::Span> columns = detail::spans(width, output.width);
  const std::vector<detail::Span> rows = detail::spans(height, output.height);
  std::vector<std::uint8_t> out(static_cast<std::size_t>(output.width) *
                                static_cast<std::size_t>(output.height) * 4);
  for (int y = 0; y < output.height; ++y) {
    for (int x = 0; x < output.width; ++x) {
      double area = 0.0;
      double alpha = 0.0;
      double colour[3] = {0.0, 0.0, 0.0};
      const detail::Span &row = rows[static_cast<std::size_t>(y)];
      const detail::Span &column = columns[static_cast<std::size_t>(x)];
      for (std::size_t j = 0; j < row.weights.size(); ++j) {
        const std::uint8_t *line =
            rgba + static_cast<std::size_t>(row.first +
                                            static_cast<int>(j)) *
                       static_cast<std::size_t>(width) * 4;
        for (std::size_t i = 0; i < column.weights.size(); ++i) {
          const double weight = row.weights[j] * column.weights[i];
          const std::uint8_t *pixel =
              line + static_cast<std::size_t>(column.first +
                                              static_cast<int>(i)) *
                         4;
          const double covered = weight * pixel[3];
          area += weight;
          alpha += covered;
          colour[0] += covered * pixel[0];
          colour[1] += covered * pixel[1];
          colour[2] += covered * pixel[2];
        }
      }
      std::uint8_t *dst =
          out.data() + (static_cast<std::size_t>(y) *
                            static_cast<std::size_t>(output.width) +
                        static_cast<std::size_t>(x)) *
                           4;
      // Transparent box stays zero, not invisible encoder RGB.
      if (alpha > 0.0) {
        dst[0] = detail::byte(colour[0] / alpha);
        dst[1] = detail::byte(colour[1] / alpha);
        dst[2] = detail::byte(colour[2] / alpha);
        dst[3] = detail::byte(alpha / area);
      }
    }
  }
  return out;
}

} // namespace afterhours::image_resample
