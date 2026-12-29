#pragma once

#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <memory>
#include <span>
#include <stop_token>
#include <vector>
#ifdef __APPLE__
#include <dlfcn.h>
#endif

#include "drawing_helpers.h"
#include "logging.h"

#ifndef AFTER_HOURS_SOKOL
#if defined(AFTERHOURS_STB_IMAGE_IMPLEMENTATION) && !defined(STB_IMAGE_IMPLEMENTATION)
#define STB_IMAGE_IMPLEMENTATION
#endif
#if defined(AFTERHOURS_STB_IMAGE_IMPLEMENTATION) && !defined(STB_IMAGE_WRITE_IMPLEMENTATION)
#define STB_IMAGE_WRITE_IMPLEMENTATION
#endif
#include <stb/stb_image.h>
#include <stb/stb_image_write.h>
#endif

namespace afterhours {

struct ImageSize {
  int width = 0;
  int height = 0;
};

struct ImageLimits {
  int max_dimension = 16384;
  std::size_t max_bytes = std::size_t{256} << 20;
  std::size_t max_encoded_bytes = 0;
};

struct Image {
  int width = 0;
  int height = 0;
  std::vector<std::uint8_t> rgba;

  Color pixel(int x, int y) const {
    if (x < 0 || y < 0 || x >= width || y >= height) {
      log_error("Image::pixel({}, {}) is outside {}x{}", x, y, width, height);
      std::abort();
    }
    const std::uint8_t *p =
        rgba.data() + (static_cast<std::size_t>(y) *
                           static_cast<std::size_t>(width) +
                       static_cast<std::size_t>(x)) *
                          4;
    return Color{p[0], p[1], p[2], p[3]};
  }
};

namespace image_detail {

#ifdef __APPLE__
// ImageIO reaches MacTypes.h, whose global Size collides with consumers'
// own unqualified Size. This header is pulled in by font_atlas.h and the
// e2e harness, so including it everywhere isn't an option and neither is
// a .cpp nobody was told to compile. Load the frameworks when stb has
// already refused the bytes, the way appearance.h reads the Objective-C
// runtime. That also leaves consumers with no ImageIO link flag to add.
struct PlatformImageAPI {
  using Ref = const void *;
  struct Rect {
    double x, y, width, height;
  };
  void (*release)(Ref) = nullptr;
  Ref (*data_no_copy)(Ref, const std::uint8_t *, long, Ref) = nullptr;
  Ref (*source_with_data)(Ref, Ref) = nullptr;
  size_t (*source_count)(Ref) = nullptr;
  Ref (*copy_properties)(Ref, size_t, Ref) = nullptr;
  Ref (*dictionary_value)(Ref, Ref) = nullptr;
  unsigned char (*number_value)(Ref, long, void *) = nullptr;
  Ref (*create_image)(Ref, size_t, Ref) = nullptr;
  Ref (*color_space)(Ref) = nullptr;
  Ref (*bitmap_context)(void *, size_t, size_t, size_t, size_t, Ref,
                        std::uint32_t) = nullptr;
  void (*clear_rect)(Ref, Rect) = nullptr;
  void (*draw_image)(Ref, Rect, Ref) = nullptr;
  Ref allocator_null = nullptr;
  Ref pixel_width = nullptr;
  Ref pixel_height = nullptr;
  Ref srgb = nullptr;

  bool ok() const {
    return release && data_no_copy && source_with_data && source_count &&
           copy_properties && dictionary_value && number_value &&
           create_image && color_space && bitmap_context && clear_rect &&
           draw_image && allocator_null && pixel_width && pixel_height && srgb;
  }
};

inline const PlatformImageAPI *platform_image_api() {
  static const PlatformImageAPI *api = [] {
    static PlatformImageAPI loaded;
    const auto framework = [](const char *name) {
      const std::string path = std::string("/System/Library/Frameworks/") +
                               name + ".framework/" + name;
      return dlopen(path.c_str(), RTLD_LAZY | RTLD_LOCAL);
    };
    void *cf = framework("CoreFoundation");
    void *cg = framework("CoreGraphics");
    void *io = framework("ImageIO");
    if (!cf || !cg || !io)
      return static_cast<PlatformImageAPI *>(nullptr);
    const auto sym = [](void *handle, const char *name, auto &slot) {
      slot = reinterpret_cast<std::remove_reference_t<decltype(slot)>>(
          dlsym(handle, name));
    };
    const auto constant = [](void *handle, const char *name) {
      auto *value = static_cast<PlatformImageAPI::Ref *>(dlsym(handle, name));
      return value ? *value : nullptr;
    };
    sym(cf, "CFRelease", loaded.release);
    sym(cf, "CFDataCreateWithBytesNoCopy", loaded.data_no_copy);
    sym(cf, "CFDictionaryGetValue", loaded.dictionary_value);
    sym(cf, "CFNumberGetValue", loaded.number_value);
    loaded.allocator_null = constant(cf, "kCFAllocatorNull");
    sym(io, "CGImageSourceCreateWithData", loaded.source_with_data);
    sym(io, "CGImageSourceGetCount", loaded.source_count);
    sym(io, "CGImageSourceCopyPropertiesAtIndex", loaded.copy_properties);
    sym(io, "CGImageSourceCreateImageAtIndex", loaded.create_image);
    loaded.pixel_width = constant(io, "kCGImagePropertyPixelWidth");
    loaded.pixel_height = constant(io, "kCGImagePropertyPixelHeight");
    sym(cg, "CGColorSpaceCreateWithName", loaded.color_space);
    sym(cg, "CGBitmapContextCreate", loaded.bitmap_context);
    sym(cg, "CGContextClearRect", loaded.clear_rect);
    sym(cg, "CGContextDrawImage", loaded.draw_image);
    loaded.srgb = constant(cg, "kCGColorSpaceSRGB");
    return loaded.ok() ? &loaded : nullptr;
  }();
  return api;
}

// kCFNumberIntType, and premultiplied RGBA in 32-bit big-endian order.
inline constexpr long CF_NUMBER_INT = 9;
inline constexpr std::uint32_t CG_PREMULTIPLIED_RGBA = 1u | (4u << 12);

struct CFReleaseDeleter {
  void operator()(PlatformImageAPI::Ref ref) const {
    if (ref)
      platform_image_api()->release(ref);
  }
};
using CFOwned = std::unique_ptr<const void, CFReleaseDeleter>;

struct PlatformSource {
  CFOwned source;
  size_t index = 0;
  int width = 0;
  int height = 0;
};

inline PlatformSource platform_source(std::span<const std::uint8_t> encoded) {
  PlatformSource out;
  const PlatformImageAPI *api = platform_image_api();
  if (!api)
    return out;
  CFOwned data(api->data_no_copy(nullptr, encoded.data(),
                                 static_cast<long>(encoded.size()),
                                 api->allocator_null));
  if (!data)
    return out;
  out.source = CFOwned(api->source_with_data(data.get(), nullptr));
  for (size_t i = 0; out.source && i < api->source_count(out.source.get());
       ++i) {
    CFOwned properties(api->copy_properties(out.source.get(), i, nullptr));
    if (!properties)
      continue;
    const auto number = [&](PlatformImageAPI::Ref key) {
      int value = 0;
      if (auto ref = api->dictionary_value(properties.get(), key))
        api->number_value(ref, CF_NUMBER_INT, &value);
      return value;
    };
    const int width = number(api->pixel_width);
    const int height = number(api->pixel_height);
    if (static_cast<long long>(width) * height >
        static_cast<long long>(out.width) * out.height) {
      out.index = i;
      out.width = width;
      out.height = height;
    }
  }
  return out;
}

inline std::optional<Image> platform_pixels(const PlatformSource &source) {
  const PlatformImageAPI *api = platform_image_api();
  if (!api || !source.source)
    return std::nullopt;
  CFOwned image(api->create_image(source.source.get(), source.index, nullptr));
  CFOwned space(api->color_space(api->srgb));
  if (!image || !space)
    return std::nullopt;
  Image out{source.width, source.height,
            std::vector<std::uint8_t>(static_cast<size_t>(source.width) *
                                      static_cast<size_t>(source.height) * 4)};
  CFOwned context(api->bitmap_context(
                      out.rgba.data(), static_cast<size_t>(source.width),
                      static_cast<size_t>(source.height), 8,
                      static_cast<size_t>(source.width) * 4, space.get(),
                      CG_PREMULTIPLIED_RGBA));
  if (!context)
    return std::nullopt;
  const PlatformImageAPI::Rect rect{0, 0, static_cast<double>(source.width),
                                    static_cast<double>(source.height)};
  api->clear_rect(context.get(), rect);
  api->draw_image(context.get(), rect, image.get());
  for (size_t i = 0; i + 3 < out.rgba.size(); i += 4)
    if (const unsigned alpha = out.rgba[i + 3]; alpha && alpha < 255)
      for (size_t c = 0; c < 3; ++c)
        out.rgba[i + c] = static_cast<std::uint8_t>(std::min(
            255u, (out.rgba[i + c] * 255u + alpha / 2) / alpha));
  return out;
}
#endif

} // namespace image_detail

inline std::optional<ImageSize>
image_size(std::span<const std::uint8_t> encoded) {
  int w = 0, h = 0, comp = 0;
  if (encoded.size() <= INT_MAX &&
      stbi_info_from_memory(encoded.data(), static_cast<int>(encoded.size()),
                            &w, &h, &comp))
    return ImageSize{w, h};
#ifdef __APPLE__
  const auto platform = image_detail::platform_source(encoded);
  if (platform.width > 0 && platform.height > 0)
    return ImageSize{platform.width, platform.height};
#endif
  log_warn("image_size: unreadable image header");
  return std::nullopt;
}

enum struct ImageDecodeStatus {
  Ok,
  Invalid,
  TooLarge,
  BudgetExhausted,
  Cancelled
};

struct DecodedByteBudget {
  explicit DecodedByteBudget(std::size_t limit_bytes) : limit(limit_bytes) {}

  bool try_reserve(std::size_t bytes) {
    std::size_t current = reserved.load();
    do {
      if (bytes > limit - std::min(current, limit))
        return false;
    } while (!reserved.compare_exchange_weak(current, current + bytes));
    return true;
  }

  void release(std::size_t bytes) { reserved.fetch_sub(bytes); }
  [[nodiscard]] std::size_t reserved_bytes() const { return reserved.load(); }
  [[nodiscard]] std::size_t limit_bytes() const { return limit; }

private:
  std::size_t limit;
  std::atomic<std::size_t> reserved{0};
};

struct DecodedImage {
  Image image;
  std::shared_ptr<DecodedByteBudget> budget;
  std::size_t reserved_bytes = 0;

  DecodedImage() = default;
  DecodedImage(Image decoded, std::shared_ptr<DecodedByteBudget> b,
               std::size_t bytes)
      : image(std::move(decoded)), budget(std::move(b)),
        reserved_bytes(bytes) {}
  DecodedImage(DecodedImage &&other) noexcept
      : image(std::move(other.image)), budget(std::move(other.budget)),
        reserved_bytes(std::exchange(other.reserved_bytes, 0)) {}
  DecodedImage &operator=(DecodedImage &&other) noexcept {
    if (this != &other) {
      reset();
      image = std::move(other.image);
      budget = std::move(other.budget);
      reserved_bytes = std::exchange(other.reserved_bytes, 0);
    }
    return *this;
  }
  DecodedImage(const DecodedImage &) = delete;
  DecodedImage &operator=(const DecodedImage &) = delete;
  ~DecodedImage() { reset(); }

  void reset() {
    if (budget && reserved_bytes)
      budget->release(reserved_bytes);
    reserved_bytes = 0;
    budget.reset();
    image = Image{};
  }
};

struct ImageDecodeOptions {
  ImageLimits limits;
  std::shared_ptr<DecodedByteBudget> budget;
  std::stop_token stop;
};

struct ImageDecodeResult {
  ImageDecodeStatus status = ImageDecodeStatus::Invalid;
  std::optional<DecodedImage> decoded;

  [[nodiscard]] bool ok() const {
    return status == ImageDecodeStatus::Ok && decoded.has_value();
  }
};

inline ImageDecodeResult decode_image(std::span<const std::uint8_t> encoded,
                                      const ImageDecodeOptions &options) {
  const auto &limits = options.limits;
  if (options.stop.stop_requested())
    return {ImageDecodeStatus::Cancelled, std::nullopt};
  if (limits.max_encoded_bytes && encoded.size() > limits.max_encoded_bytes)
    return {ImageDecodeStatus::TooLarge, std::nullopt};
  int w = 0, h = 0, comp = 0;
  const bool stb =
      encoded.size() <= INT_MAX &&
      stbi_info_from_memory(encoded.data(), static_cast<int>(encoded.size()),
                            &w, &h, &comp);
#ifdef __APPLE__
  image_detail::PlatformSource platform;
  if (!stb) {
    platform = image_detail::platform_source(encoded);
    w = platform.width;
    h = platform.height;
  }
#endif
  if (w <= 0 || h <= 0) {
    log_warn("decode_image: unreadable image header");
    return {ImageDecodeStatus::Invalid, std::nullopt};
  }
  const std::size_t bytes =
      static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4;
  if (w > limits.max_dimension || h > limits.max_dimension ||
      bytes > limits.max_bytes) {
    log_warn("decode_image: {}x{} exceeds limits ({} px, {} bytes)", w, h,
             limits.max_dimension, limits.max_bytes);
    return {ImageDecodeStatus::TooLarge, std::nullopt};
  }
  if (options.stop.stop_requested())
    return {ImageDecodeStatus::Cancelled, std::nullopt};
  if (options.budget && !options.budget->try_reserve(bytes))
    return {ImageDecodeStatus::BudgetExhausted, std::nullopt};
  const auto give_back = [&] {
    if (options.budget)
      options.budget->release(bytes);
  };

  std::optional<Image> image;
  if (stb) {
    int decoded_w = 0, decoded_h = 0;
    stbi_uc *pixels = stbi_load_from_memory(
        encoded.data(), static_cast<int>(encoded.size()), &decoded_w,
        &decoded_h, &comp, 4);
    if (pixels) {
      image = Image{decoded_w, decoded_h,
                    std::vector<std::uint8_t>(
                        pixels, pixels + static_cast<std::size_t>(decoded_w) *
                                             static_cast<std::size_t>(decoded_h) *
                                             4)};
      stbi_image_free(pixels);
    } else {
      log_warn("decode_image: {}", stbi_failure_reason());
    }
  }
#ifdef __APPLE__
  else {
    image = image_detail::platform_pixels(platform);
  }
#endif
  if (!image) {
    give_back();
    return {ImageDecodeStatus::Invalid, std::nullopt};
  }
  if (options.stop.stop_requested()) {
    give_back();
    return {ImageDecodeStatus::Cancelled, std::nullopt};
  }
  ImageDecodeResult out;
  out.status = ImageDecodeStatus::Ok;
  out.decoded.emplace(std::move(*image), options.budget,
                      options.budget ? bytes : 0);
  return out;
}

inline std::optional<Image> decode_image(std::span<const std::uint8_t> encoded,
                                         ImageLimits limits = {}) {
  auto result = decode_image(encoded, ImageDecodeOptions{.limits = limits});
  if (!result.ok())
    return std::nullopt;
  return std::move(result.decoded->image);
}

inline std::optional<ImageSize> image_size(const std::filesystem::path &path) {
  int w = 0, h = 0, comp = 0;
  if (stbi_info(path.string().c_str(), &w, &h, &comp))
    return ImageSize{w, h};
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    log_warn("image_size: cannot read '{}'", path.string());
    return std::nullopt;
  }
  const std::vector<std::uint8_t> bytes(std::istreambuf_iterator<char>(file),
                                        {});
  return image_size(bytes);
}

inline std::optional<Image> load_image(const std::filesystem::path &path,
                                       ImageLimits limits = {}) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    log_warn("load_image: cannot open '{}'", path.string());
    return std::nullopt;
  }
  const std::vector<std::uint8_t> bytes(std::istreambuf_iterator<char>(file),
                                        {});
  return decode_image(bytes, limits);
}

inline std::optional<Image> make_image(int width, int height, Color color,
                                       ImageLimits limits = {}) {
  const std::size_t bytes =
      static_cast<std::size_t>(std::max(0, width)) *
      static_cast<std::size_t>(std::max(0, height)) * 4;
  if (width <= 0 || height <= 0 || width > limits.max_dimension ||
      height > limits.max_dimension || bytes > limits.max_bytes) {
    log_warn("make_image: {}x{} exceeds limits ({} px, {} bytes)", width,
             height, limits.max_dimension, limits.max_bytes);
    return std::nullopt;
  }
  Image image{width, height, std::vector<std::uint8_t>(bytes)};
  for (std::size_t i = 0; i + 3 < image.rgba.size(); i += 4) {
    image.rgba[i] = color.r;
    image.rgba[i + 1] = color.g;
    image.rgba[i + 2] = color.b;
    image.rgba[i + 3] = color.a;
  }
  return image;
}

// CPU-side filled rectangle for procedural test cards and baked masks.
// Clipped to the image; partially or fully off-image rects are safe.
inline void draw_rectangle(Image &image, RectangleType rect, Color color) {
  const std::size_t expected = static_cast<std::size_t>(std::max(0, image.width)) *
                               static_cast<std::size_t>(std::max(0, image.height)) * 4;
  if (image.width <= 0 || image.height <= 0 || image.rgba.size() < expected) {
    log_warn("draw_rectangle: image is empty or truncated");
    return;
  }
  const int x0 = std::max(0, static_cast<int>(std::floor(rect.x)));
  const int y0 = std::max(0, static_cast<int>(std::floor(rect.y)));
  const int x1 = std::min(image.width,
                          static_cast<int>(std::ceil(rect.x + rect.width)));
  const int y1 = std::min(image.height,
                          static_cast<int>(std::ceil(rect.y + rect.height)));
  for (int y = y0; y < y1; ++y) {
    std::uint8_t *row = image.rgba.data() +
                        (static_cast<std::size_t>(y) *
                             static_cast<std::size_t>(image.width) +
                         static_cast<std::size_t>(x0)) * 4;
    for (int x = x0; x < x1; ++x) {
      row[0] = color.r;
      row[1] = color.g;
      row[2] = color.b;
      row[3] = color.a;
      row += 4;
    }
  }
}

inline void draw_rectangle(Image &image, int x, int y, int width, int height,
                           Color color) {
  draw_rectangle(image,
                 RectangleType{static_cast<float>(x), static_cast<float>(y),
                               static_cast<float>(width),
                               static_cast<float>(height)},
                 color);
}

inline std::optional<std::vector<std::uint8_t>>
encode_image(const Image &image) {
  if (image.width <= 0 || image.height <= 0 ||
      image.rgba.size() < static_cast<std::size_t>(image.width) *
                              static_cast<std::size_t>(image.height) * 4) {
    log_warn("encode_image: image is empty or truncated");
    return std::nullopt;
  }
  std::vector<std::uint8_t> bytes;
  // to_mem needs the impl TU; raylib's lib already ships it.
  const int ok = stbi_write_png_to_func(
      [](void *context, void *data, int size) {
        auto &out = *static_cast<std::vector<std::uint8_t> *>(context);
        const auto *p = static_cast<const std::uint8_t *>(data);
        out.insert(out.end(), p, p + size);
      },
      &bytes, image.width, image.height, 4, image.rgba.data(),
      image.width * 4);
  if (ok == 0 || bytes.empty()) {
    log_warn("encode_image: PNG encode failed");
    return std::nullopt;
  }
  return bytes;
}

// ---------------------------------------------------------------------------
// CPU image operations. Image stays canonical RGBA8; format conversions
// produce FormattedImage byte buffers for consumers that need packed
// layouts (grayscale heightfields, atlas uploads, ...). All ops clip or
// reject out-of-bounds input instead of aborting (pixel() above keeps
// its aborting contract for checked access).
// ---------------------------------------------------------------------------

inline bool image_valid(const Image &image) {
  return image.width > 0 && image.height > 0 &&
         image.rgba.size() >= static_cast<std::size_t>(image.width) *
                                      static_cast<std::size_t>(image.height) *
                                      4;
}

inline std::optional<Color> try_pixel(const Image &image, int x, int y) {
  if (!image_valid(image) || x < 0 || y < 0 || x >= image.width ||
      y >= image.height)
    return std::nullopt;
  const std::uint8_t *p =
      image.rgba.data() +
      (static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) +
       static_cast<std::size_t>(x)) *
          4;
  return Color{p[0], p[1], p[2], p[3]};
}

inline void draw_pixel(Image &image, int x, int y, Color color) {
  if (!image_valid(image) || x < 0 || y < 0 || x >= image.width ||
      y >= image.height)
    return;
  std::uint8_t *p =
      image.rgba.data() +
      (static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) +
       static_cast<std::size_t>(x)) *
          4;
  p[0] = color.r;
  p[1] = color.g;
  p[2] = color.b;
  p[3] = color.a;
}

inline void draw_rectangle_lines(Image &image, RectangleType rect,
                                 float thickness, Color color) {
  const int t = std::max(1, static_cast<int>(std::round(thickness)));
  draw_rectangle(image, RectangleType{rect.x, rect.y, rect.width,
                                      static_cast<float>(t)},
                 color);
  draw_rectangle(image,
                 RectangleType{rect.x, rect.y + rect.height - t, rect.width,
                               static_cast<float>(t)},
                 color);
  draw_rectangle(image,
                 RectangleType{rect.x, rect.y, static_cast<float>(t),
                               rect.height},
                 color);
  draw_rectangle(image,
                 RectangleType{rect.x + rect.width - t, rect.y,
                               static_cast<float>(t), rect.height},
                 color);
}

inline void draw_circle(Image &image, int cx, int cy, float radius,
                        Color color) {
  if (!image_valid(image) || radius <= 0.f)
    return;
  const int x0 = std::max(0, static_cast<int>(std::floor(cx - radius)));
  const int x1 = std::min(image.width - 1,
                          static_cast<int>(std::ceil(cx + radius)));
  const int y0 = std::max(0, static_cast<int>(std::floor(cy - radius)));
  const int y1 = std::min(image.height - 1,
                          static_cast<int>(std::ceil(cy + radius)));
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) {
      const float dx = x - cx, dy = y - cy;
      if (dx * dx + dy * dy <= radius * radius)
        draw_pixel(image, x, y, color);
    }
}

inline void draw_circle_lines(Image &image, int cx, int cy, float radius,
                              Color color) {
  if (!image_valid(image) || radius <= 0.f)
    return;
  const int steps = std::max(8, static_cast<int>(radius * 8));
  for (int i = 0; i < steps; i++) {
    const float a = 2.f * PI * static_cast<float>(i) / steps;
    draw_pixel(image, static_cast<int>(std::round(cx + std::cos(a) * radius)),
               static_cast<int>(std::round(cy + std::sin(a) * radius)), color);
  }
}

inline void draw_line_ex(Image &image, Vector2Type p1, Vector2Type p2,
                         float thickness, Color color) {
  if (!image_valid(image))
    return;
  const float half = std::max(0.5f, thickness * 0.5f);
  const int x0 = std::max(
      0, static_cast<int>(std::floor(std::min(p1.x, p2.x) - half - 1)));
  const int x1 = std::min(
      image.width - 1,
      static_cast<int>(std::ceil(std::max(p1.x, p2.x) + half + 1)));
  const int y0 = std::max(
      0, static_cast<int>(std::floor(std::min(p1.y, p2.y) - half - 1)));
  const int y1 = std::min(
      image.height - 1,
      static_cast<int>(std::ceil(std::max(p1.y, p2.y) + half + 1)));
  // Rasterize by segment distance directly: raylib's
  // CheckCollisionPointLine is strict (distance < threshold), which
  // would drop pixel centres lying exactly on the line.
  const float dx = p2.x - p1.x, dy = p2.y - p1.y;
  const float len_sq = dx * dx + dy * dy;
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) {
      float t = len_sq > 0.f
                    ? ((x - p1.x) * dx + (y - p1.y) * dy) / len_sq
                    : 0.f;
      t = std::clamp(t, 0.f, 1.f);
      const float nx = p1.x + t * dx - x;
      const float ny = p1.y + t * dy - y;
      if (nx * nx + ny * ny <= half * half)
        draw_pixel(image, x, y, color);
    }
}

inline void flip_vertical(Image &image) {
  if (!image_valid(image))
    return;
  const std::size_t row = static_cast<std::size_t>(image.width) * 4;
  for (int y = 0; y < image.height / 2; y++)
    std::swap_ranges(image.rgba.begin() + y * row,
                     image.rgba.begin() + (y + 1) * row,
                     image.rgba.begin() +
                         static_cast<std::size_t>(image.height - 1 - y) * row);
}

inline void flip_horizontal(Image &image) {
  if (!image_valid(image))
    return;
  for (int y = 0; y < image.height; y++)
    for (int x = 0; x < image.width / 2; x++) {
      const auto a = try_pixel(image, x, y);
      const auto b = try_pixel(image, image.width - 1 - x, y);
      if (a && b) {
        draw_pixel(image, x, y, *b);
        draw_pixel(image, image.width - 1 - x, y, *a);
      }
    }
}

inline void color_replace(Image &image, Color from, Color to) {
  if (!image_valid(image))
    return;
  for (std::size_t i = 0; i + 3 < image.rgba.size(); i += 4)
    if (image.rgba[i] == from.r && image.rgba[i + 1] == from.g &&
        image.rgba[i + 2] == from.b && image.rgba[i + 3] == from.a) {
      image.rgba[i] = to.r;
      image.rgba[i + 1] = to.g;
      image.rgba[i + 2] = to.b;
      image.rgba[i + 3] = to.a;
    }
}

inline void color_grayscale(Image &image) {
  if (!image_valid(image))
    return;
  for (std::size_t i = 0; i + 3 < image.rgba.size(); i += 4) {
    const auto g = static_cast<std::uint8_t>(
        0.299f * image.rgba[i] + 0.587f * image.rgba[i + 1] +
        0.114f * image.rgba[i + 2]);
    image.rgba[i] = image.rgba[i + 1] = image.rgba[i + 2] = g;
  }
}

inline void color_invert(Image &image) {
  if (!image_valid(image))
    return;
  for (std::size_t i = 0; i + 3 < image.rgba.size(); i += 4) {
    image.rgba[i] = 255 - image.rgba[i];
    image.rgba[i + 1] = 255 - image.rgba[i + 1];
    image.rgba[i + 2] = 255 - image.rgba[i + 2];
  }
}

inline void color_tint(Image &image, Color tint) {
  if (!image_valid(image))
    return;
  for (std::size_t i = 0; i + 3 < image.rgba.size(); i += 4) {
    image.rgba[i] = static_cast<std::uint8_t>(image.rgba[i] * tint.r / 255);
    image.rgba[i + 1] =
        static_cast<std::uint8_t>(image.rgba[i + 1] * tint.g / 255);
    image.rgba[i + 2] =
        static_cast<std::uint8_t>(image.rgba[i + 2] * tint.b / 255);
    image.rgba[i + 3] =
        static_cast<std::uint8_t>(image.rgba[i + 3] * tint.a / 255);
  }
}

// Contrast in raylib's -100..100 convention.
inline void color_contrast(Image &image, float contrast) {
  if (!image_valid(image))
    return;
  const float c = std::clamp(contrast, -100.f, 100.f) / 100.f;
  const float factor = (1.f + c) / (1.f - c);
  for (std::size_t i = 0; i + 3 < image.rgba.size(); i += 4)
    for (int ch = 0; ch < 3; ch++) {
      const float v = (image.rgba[i + ch] / 255.f - 0.5f) * factor + 0.5f;
      image.rgba[i + ch] = static_cast<std::uint8_t>(
          std::clamp(v, 0.f, 1.f) * 255.f);
    }
}

inline void color_brightness(Image &image, int delta) {
  if (!image_valid(image))
    return;
  for (std::size_t i = 0; i + 3 < image.rgba.size(); i += 4)
    for (int ch = 0; ch < 3; ch++)
      image.rgba[i + ch] = static_cast<std::uint8_t>(
          std::clamp(image.rgba[i + ch] + delta, 0, 255));
}

inline bool crop(Image &image, RectangleType rect) {
  if (!image_valid(image))
    return false;
  const int x0 = std::max(0, static_cast<int>(std::floor(rect.x)));
  const int y0 = std::max(0, static_cast<int>(std::floor(rect.y)));
  const int x1 = std::min(image.width,
                          static_cast<int>(std::ceil(rect.x + rect.width)));
  const int y1 = std::min(image.height,
                          static_cast<int>(std::ceil(rect.y + rect.height)));
  if (x1 <= x0 || y1 <= y0)
    return false;
  Image out{x1 - x0, y1 - y0,
            std::vector<std::uint8_t>(
                static_cast<std::size_t>(x1 - x0) *
                static_cast<std::size_t>(y1 - y0) * 4)};
  for (int y = y0; y < y1; y++)
    std::copy(image.rgba.begin() + (static_cast<std::size_t>(y) * image.width +
                                    x0) *
                                        4,
              image.rgba.begin() + (static_cast<std::size_t>(y) * image.width +
                                    x1) *
                                        4,
              out.rgba.begin() + static_cast<std::size_t>(y - y0) *
                                     static_cast<std::size_t>(out.width) * 4);
  image = std::move(out);
  return true;
}

inline std::optional<Image> from_image(const Image &image, RectangleType rect) {
  Image copy = image;
  if (!crop(copy, rect))
    return std::nullopt;
  return copy;
}

inline bool resize(Image &image, int new_width, int new_height,
                   ImageLimits limits = {}) {
  auto out = make_image(new_width, new_height, Color{0, 0, 0, 0}, limits);
  if (!out || !image_valid(image))
    return false;
  for (int y = 0; y < new_height; y++) {
    const float sy = (y + 0.5f) * image.height / new_height - 0.5f;
    const int y0 = std::clamp(static_cast<int>(std::floor(sy)), 0, image.height - 1);
    const int y1 = std::min(y0 + 1, image.height - 1);
    const float fy = std::clamp(sy - y0, 0.f, 1.f);
    for (int x = 0; x < new_width; x++) {
      const float sx = (x + 0.5f) * image.width / new_width - 0.5f;
      const int x0 = std::clamp(static_cast<int>(std::floor(sx)), 0, image.width - 1);
      const int x1 = std::min(x0 + 1, image.width - 1);
      const float fx = std::clamp(sx - x0, 0.f, 1.f);
      const auto p00 = *try_pixel(image, x0, y0);
      const auto p10 = *try_pixel(image, x1, y0);
      const auto p01 = *try_pixel(image, x0, y1);
      const auto p11 = *try_pixel(image, x1, y1);
      const auto mix = [&](std::uint8_t a, std::uint8_t b, std::uint8_t c,
                           std::uint8_t d) {
        return static_cast<std::uint8_t>(
            (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy);
      };
      draw_pixel(*out, x, y,
                 Color{mix(p00.r, p10.r, p01.r, p11.r),
                       mix(p00.g, p10.g, p01.g, p11.g),
                       mix(p00.b, p10.b, p01.b, p11.b),
                       mix(p00.a, p10.a, p01.a, p11.a)});
    }
  }
  image = std::move(*out);
  return true;
}

inline bool resize_nn(Image &image, int new_width, int new_height,
                      ImageLimits limits = {}) {
  auto out = make_image(new_width, new_height, Color{0, 0, 0, 0}, limits);
  if (!out || !image_valid(image))
    return false;
  for (int y = 0; y < new_height; y++)
    for (int x = 0; x < new_width; x++) {
      const int sx = x * image.width / new_width;
      const int sy = y * image.height / new_height;
      if (auto p = try_pixel(image, sx, sy))
        draw_pixel(*out, x, y, *p);
    }
  image = std::move(*out);
  return true;
}

inline std::optional<Image> gen_image_color(int width, int height, Color color,
                                            ImageLimits limits = {}) {
  return make_image(width, height, color, limits);
}

inline std::optional<Image> gen_image_checked(int width, int height,
                                              int checks_x, int checks_y,
                                              Color col1, Color col2,
                                              ImageLimits limits = {}) {
  auto image = make_image(width, height, col1, limits);
  if (!image)
    return std::nullopt;
  for (int y = 0; y < height; y++)
    for (int x = 0; x < width; x++) {
      const int cx = checks_x > 0 ? x * checks_x / width : 0;
      const int cy = checks_y > 0 ? y * checks_y / height : 0;
      if ((cx + cy) % 2 == 1)
        draw_pixel(*image, x, y, col2);
    }
  return image;
}

inline std::optional<Image> gen_image_gradient_radial(int width, int height,
                                                      float density,
                                                      Color inner, Color outer,
                                                      ImageLimits limits = {}) {
  auto image = make_image(width, height, outer, limits);
  if (!image)
    return std::nullopt;
  const float cx = width * 0.5f, cy = height * 0.5f;
  const float max_d = std::max(cx, cy);
  for (int y = 0; y < height; y++)
    for (int x = 0; x < width; x++) {
      const float d = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
      const float t = std::clamp(std::pow(d / max_d, density), 0.f, 1.f);
      draw_pixel(*image, x, y,
                 Color{static_cast<std::uint8_t>(inner.r + (outer.r - inner.r) * t),
                       static_cast<std::uint8_t>(inner.g + (outer.g - inner.g) * t),
                       static_cast<std::uint8_t>(inner.b + (outer.b - inner.b) * t),
                       static_cast<std::uint8_t>(inner.a + (outer.a - inner.a) * t)});
    }
  return image;
}

// Deterministic value-noise fBm (afterhours' own noise; not raylib's
// Perlin permutation, so bytes differ from GenImagePerlinNoise).
inline std::optional<Image> gen_image_value_noise(int width, int height,
                                                  int offset_x, int offset_y,
                                                  float scale,
                                                  ImageLimits limits = {}) {
  auto image = make_image(width, height, Color{0, 0, 0, 255}, limits);
  if (!image || scale <= 0.f)
    return std::nullopt;
  const auto hash = [](int x, int y) {
    std::uint32_t h = static_cast<std::uint32_t>(x * 374761393 + y * 668265263);
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xffffff) / 16777215.f;
  };
  const auto noise = [&](float x, float y) {
    const int x0 = static_cast<int>(std::floor(x));
    const int y0 = static_cast<int>(std::floor(y));
    const float fx = x - x0, fy = y - y0;
    const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    const float a = hash(x0, y0), b = hash(x0 + 1, y0), c = hash(x0, y0 + 1),
                d = hash(x0 + 1, y0 + 1);
    return a + (b - a) * sx + (c - a) * sy + (a - b - c + d) * sx * sy;
  };
  for (int y = 0; y < height; y++)
    for (int x = 0; x < width; x++) {
      float v = 0.f, amp = 0.5f, freq = scale;
      for (int o = 0; o < 4; o++) {
        v += amp * noise((x + offset_x) * freq / width * 8.f,
                         (y + offset_y) * freq / height * 8.f);
        amp *= 0.5f;
        freq *= 2.f;
      }
      const auto g = static_cast<std::uint8_t>(
          std::clamp(v, 0.f, 1.f) * 255.f);
      draw_pixel(*image, x, y, Color{g, g, g, 255});
    }
  return image;
}

enum class PixelFormat { RGBA8, RGB8, Grayscale, GrayAlpha };

struct FormattedImage {
  int width = 0;
  int height = 0;
  PixelFormat format = PixelFormat::RGBA8;
  std::vector<std::uint8_t> bytes;
};

inline int pixel_format_channels(PixelFormat format) {
  switch (format) {
  case PixelFormat::RGBA8: return 4;
  case PixelFormat::RGB8: return 3;
  case PixelFormat::GrayAlpha: return 2;
  case PixelFormat::Grayscale: return 1;
  }
  return 4;
}

inline std::optional<FormattedImage> convert_format(const Image &image,
                                                    PixelFormat format) {
  if (!image_valid(image))
    return std::nullopt;
  FormattedImage out{image.width, image.height, format, {}};
  out.bytes.resize(static_cast<std::size_t>(image.width) *
                   static_cast<std::size_t>(image.height) *
                   static_cast<std::size_t>(pixel_format_channels(format)));
  for (int y = 0; y < image.height; y++)
    for (int x = 0; x < image.width; x++) {
      const Color c = *try_pixel(image, x, y);
      std::uint8_t *dst =
          out.bytes.data() +
          (static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) +
           static_cast<std::size_t>(x)) *
              static_cast<std::size_t>(pixel_format_channels(format));
      const auto gray = static_cast<std::uint8_t>(
          0.299f * c.r + 0.587f * c.g + 0.114f * c.b);
      switch (format) {
      case PixelFormat::RGBA8:
        dst[0] = c.r; dst[1] = c.g; dst[2] = c.b; dst[3] = c.a;
        break;
      case PixelFormat::RGB8:
        dst[0] = c.r; dst[1] = c.g; dst[2] = c.b;
        break;
      case PixelFormat::GrayAlpha:
        dst[0] = gray; dst[1] = c.a;
        break;
      case PixelFormat::Grayscale:
        dst[0] = gray;
        break;
      }
    }
  return out;
}

inline std::optional<Image> image_from_formatted(const FormattedImage &in) {
  const std::size_t need = static_cast<std::size_t>(std::max(0, in.width)) *
                           static_cast<std::size_t>(std::max(0, in.height)) *
                           static_cast<std::size_t>(
                               pixel_format_channels(in.format));
  if (in.width <= 0 || in.height <= 0 || in.bytes.size() < need)
    return std::nullopt;
  auto out = make_image(in.width, in.height, Color{0, 0, 0, 255});
  if (!out)
    return std::nullopt;
  const int ch = pixel_format_channels(in.format);
  for (int y = 0; y < in.height; y++)
    for (int x = 0; x < in.width; x++) {
      const std::uint8_t *src =
          in.bytes.data() +
          (static_cast<std::size_t>(y) * static_cast<std::size_t>(in.width) +
           static_cast<std::size_t>(x)) *
              static_cast<std::size_t>(ch);
      Color c{0, 0, 0, 255};
      switch (in.format) {
      case PixelFormat::RGBA8: c = {src[0], src[1], src[2], src[3]}; break;
      case PixelFormat::RGB8: c = {src[0], src[1], src[2], 255}; break;
      case PixelFormat::GrayAlpha: c = {src[0], src[0], src[0], src[1]}; break;
      case PixelFormat::Grayscale: c = {src[0], src[0], src[0], 255}; break;
      }
      draw_pixel(*out, x, y, c);
    }
  return out;
}

// Texture bridges. Texture -> image goes through read_texture_rgba, so it
// works on every backend with GPU readback; image -> texture uploads.
inline std::optional<Image>
image_from_texture(TextureType texture,
                   std::optional<RectangleType> rect = std::nullopt,
                   bool flip = false) {
  auto shot = read_texture_rgba(texture, rect, flip);
  if (!shot)
    return std::nullopt;
  return Image{shot->width, shot->height, std::move(shot->pixels)};
}

// ---------------------------------------------------------------------------
// Ink extent: where a sprite's pixels actually are inside its atlas cell.
//
// An atlas rect is mostly padding -- a pin, a chevron, a glyph with room to
// breathe -- so "draw this 32px cell at 16px" says nothing about how big the
// mark came out, and sizing an 8px mark was build, measure, repeat (hanabi
// friction #114, two builds for one mark). Measure the alpha once, keep the
// SpriteInk, and both questions become arithmetic: where will the ink land
// for a given destination, and what destination makes the ink the size I
// asked for.
// ---------------------------------------------------------------------------

// Tight bounds of texels with alpha above `alpha_above`, in image
// coordinates, clipped to `region` (the whole image when unset). Nullopt
// when the region is empty or fully transparent -- a sprite with no ink has
// no extent, and inventing a zero rect at the origin would size it happily.
// The threshold exists for atlases with a faint halo or a baked shadow the
// caller does not count as the mark; 0 counts every texel that paints.
inline std::optional<RectangleType>
ink_bounds(const Image &image,
           std::optional<RectangleType> region = std::nullopt,
           std::uint8_t alpha_above = 0) {
  if (!image_valid(image))
    return std::nullopt;
  const RectangleType r =
      region.value_or(RectangleType{0.f, 0.f, static_cast<float>(image.width),
                                    static_cast<float>(image.height)});
  // Texels the region touches, so a fractional atlas rect measures the
  // pixels a draw would sample rather than rounding one edge away.
  const int x0 = std::clamp(static_cast<int>(std::floor(r.x)), 0, image.width);
  const int y0 =
      std::clamp(static_cast<int>(std::floor(r.y)), 0, image.height);
  const int x1 = std::clamp(static_cast<int>(std::ceil(r.x + r.width)), 0,
                            image.width);
  const int y1 = std::clamp(static_cast<int>(std::ceil(r.y + r.height)), 0,
                            image.height);
  int min_x = x1, min_y = y1, max_x = x0 - 1, max_y = y0 - 1;
  for (int y = y0; y < y1; y++) {
    const std::uint8_t *row =
        image.rgba.data() + static_cast<std::size_t>(y) *
                                static_cast<std::size_t>(image.width) * 4;
    for (int x = x0; x < x1; x++) {
      if (row[static_cast<std::size_t>(x) * 4 + 3] <= alpha_above)
        continue;
      min_x = std::min(min_x, x);
      max_x = std::max(max_x, x);
      min_y = std::min(min_y, y);
      max_y = std::max(max_y, y);
    }
  }
  if (max_x < min_x || max_y < min_y)
    return std::nullopt;
  return RectangleType{static_cast<float>(min_x), static_cast<float>(min_y),
                       static_cast<float>(max_x - min_x + 1),
                       static_cast<float>(max_y - min_y + 1)};
}

// One sprite's measured ink. This struct is the cache: measuring scans the
// cell, and nothing here re-scans, so keep one per sprite beside the atlas
// table instead of asking per frame.
struct SpriteInk {
  RectangleType source{}; // the atlas cell, image coordinates
  RectangleType ink{};    // tight alpha bounds inside it, image coordinates

  // Where the ink lands when the whole cell is drawn into `dest`, by the
  // same per-axis scale the draw uses.
  RectangleType rendered_ink(RectangleType dest) const {
    if (source.width == 0.f || source.height == 0.f)
      return {dest.x, dest.y, 0.f, 0.f};
    const float sx = dest.width / source.width;
    const float sy = dest.height / source.height;
    return {dest.x + (ink.x - source.x) * sx,
            dest.y + (ink.y - source.y) * sy, ink.width * sx,
            ink.height * sy};
  }

  // The destination that puts the ink exactly in `wanted`. Non-uniform when
  // `wanted` is not the ink's aspect -- that is what asking for a rect means;
  // the height/width spellings below keep the aspect.
  RectangleType dest_for_ink(RectangleType wanted) const {
    if (ink.width == 0.f || ink.height == 0.f)
      return wanted;
    const float sx = wanted.width / ink.width;
    const float sy = wanted.height / ink.height;
    return {wanted.x - (ink.x - source.x) * sx,
            wanted.y - (ink.y - source.y) * sy, source.width * sx,
            source.height * sy};
  }

  // An 8px mark, centred there, in one build.
  RectangleType dest_for_ink_height(float ink_height, Vector2Type center) const {
    const float scale = ink.height == 0.f ? 0.f : ink_height / ink.height;
    return dest_for_ink({center.x - ink.width * scale / 2.f,
                         center.y - ink_height / 2.f, ink.width * scale,
                         ink_height});
  }
  RectangleType dest_for_ink_width(float ink_width, Vector2Type center) const {
    const float scale = ink.width == 0.f ? 0.f : ink_width / ink.width;
    return dest_for_ink({center.x - ink_width / 2.f,
                         center.y - ink.height * scale / 2.f, ink_width,
                         ink.height * scale});
  }
};

inline std::optional<SpriteInk>
sprite_ink(const Image &image, RectangleType source,
           std::uint8_t alpha_above = 0) {
  auto ink = ink_bounds(image, source, alpha_above);
  if (!ink)
    return std::nullopt;
  return SpriteInk{source, *ink};
}

// The same measurement for a texture nobody kept the CPU pixels for, through
// the backend readback. Nullopt where the backend cannot read back, rather
// than a guess. This waits on the GPU: measure at load, not per frame, and
// not inside a draw pass.
inline std::optional<SpriteInk>
sprite_ink(TextureType texture, RectangleType source,
           std::uint8_t alpha_above = 0) {
  auto cell = image_from_texture(texture, source);
  if (!cell)
    return std::nullopt;
  auto ink = ink_bounds(*cell, std::nullopt, alpha_above);
  if (!ink)
    return std::nullopt;
  ink->x += source.x;
  ink->y += source.y;
  return SpriteInk{source, *ink};
}

// Capture the last presented frame. Call after end_drawing: the
// readback waits for GPU completion of committed work.
inline std::optional<Image> image_from_screen() {
  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  if (!shot)
    return std::nullopt;
  return Image{shot->width, shot->height, std::move(shot->pixels)};
}

inline OwnedTexture texture_from_image(
    const Image &image, int filter = TEXTURE_FILTER_TRILINEAR) {
  if (!image_valid(image))
    return {};
  return OwnedTexture::from_rgba(image.rgba, image.width, image.height,
                                 filter);
}

// Draw text into a CPU image by rendering it to a scratch render target
// and compositing the readback (alpha-over). Returns false when the
// backend cannot read back. Position is the text top-left in image space.
// Call outside begin_drawing/end_drawing: the readback waits for GPU
// completion, which deadlocks against an uncommitted sokol frame.
inline bool draw_text_ex(Image &image, Font font, const char *text,
                         Vector2Type position, float font_size,
                         float spacing, Color color) {
  if (!image_valid(image) || !text)
    return false;
#ifdef AFTER_HOURS_SOKOL
  // CPU blit from the fontstash atlas: no GPU pass, so no frame-commit
  // deadlock (the render-target path below waits on GPU completion).
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  if (!ctx)
    return false;
  const int fid = (font.id != FONS_INVALID)
                      ? font.id
                      : graphics::metal_detail::g_active_font;
  if (fid == FONS_INVALID)
    return false;
  std::string shown;
  text = drawable_text(fid, text, shown);
  fonsSetFont(ctx, fid);
  fonsSetAlign(ctx, FONS_ALIGN_LEFT | FONS_ALIGN_TOP);
  fonsSetSize(ctx, font_size);
  fonsSetSpacing(ctx, spacing - 1.f);
  FONStextIter iter;
  FONSquad quad{};
  if (!fonsTextIterInit(ctx, &iter, 0, 0, text, nullptr))
    return false;
  int atlas_w = 0, atlas_h = 0;
  const unsigned char *atlas = fonsGetTextureData(ctx, &atlas_w, &atlas_h);
  if (!atlas)
    return false;
  while (fonsTextIterNext(ctx, &iter, &quad)) {
    const int dst_x0 = static_cast<int>(std::floor(position.x + quad.x0));
    const int dst_y0 = static_cast<int>(std::floor(position.y + quad.y0));
    const int dst_x1 = static_cast<int>(std::ceil(position.x + quad.x1));
    const int dst_y1 = static_cast<int>(std::ceil(position.y + quad.y1));
    for (int y = dst_y0; y < dst_y1; y++)
      for (int x = dst_x0; x < dst_x1; x++) {
        const float u = quad.s0 + (quad.s1 - quad.s0) * (x + 0.5f - position.x - quad.x0) /
                                      std::max(1e-6f, quad.x1 - quad.x0);
        const float v = quad.t0 + (quad.t1 - quad.t0) * (y + 0.5f - position.y - quad.y0) /
                                      std::max(1e-6f, quad.y1 - quad.y0);
        const int ax = std::clamp(static_cast<int>(u * atlas_w), 0, atlas_w - 1);
        const int ay = std::clamp(static_cast<int>(v * atlas_h), 0, atlas_h - 1);
        const float a = atlas[static_cast<size_t>(ay) *
                                  static_cast<size_t>(atlas_w) +
                              static_cast<size_t>(ax)] /
                        255.f * (color.a / 255.f);
        if (a <= 0.f)
          continue;
        if (auto dst = try_pixel(image, x, y)) {
          draw_pixel(image, x, y,
                     Color{static_cast<std::uint8_t>(color.r * a + dst->r * (1 - a)),
                           static_cast<std::uint8_t>(color.g * a + dst->g * (1 - a)),
                           static_cast<std::uint8_t>(color.b * a + dst->b * (1 - a)),
                           static_cast<std::uint8_t>(
                               std::max(color.a, dst->a))});
        }
      }
  }
  return true;
#else
  const Vector2Type size = measure_text(font, text, font_size, spacing);
  const int w = std::max(1, static_cast<int>(std::ceil(size.x)));
  const int h = std::max(1, static_cast<int>(std::ceil(font_size)));
  RenderTarget rt;
  rt.ensure(w, h);
  if (!rt.valid())
    return false;
  {
    RenderTarget::Scope scope(rt);
    graphics::clear_background(Color{0, 0, 0, 0});
    draw_text_ex(font, text, Vector2Type{0, 0}, font_size, spacing, color);
  }
  auto shot = capture_render_texture_rgba(rt.rt);
  if (!shot)
    return false;
  for (int y = 0; y < shot->height; y++)
    for (int x = 0; x < shot->width; x++) {
      const size_t i =
          (static_cast<size_t>(y) * static_cast<size_t>(shot->width) +
           static_cast<size_t>(x)) *
          4;
      const float a = shot->pixels[i + 3] / 255.f;
      if (a <= 0.f)
        continue;
      const int dx = static_cast<int>(position.x) + x;
      const int dy = static_cast<int>(position.y) + y;
      if (auto dst = try_pixel(image, dx, dy)) {
        draw_pixel(image, dx, dy,
                   Color{static_cast<std::uint8_t>(shot->pixels[i] * a +
                                                   dst->r * (1 - a)),
                         static_cast<std::uint8_t>(shot->pixels[i + 1] * a +
                                                   dst->g * (1 - a)),
                         static_cast<std::uint8_t>(shot->pixels[i + 2] * a +
                                                   dst->b * (1 - a)),
                         static_cast<std::uint8_t>(
                             std::max(shot->pixels[i + 3], dst->a))});
      }
    }
  return true;
#endif
}

// Byte size of w*h pixels in a raylib PixelFormat (1..23 in raylib's
// numbering: uncompressed formats scale by bytes/px, block-compressed
// formats by 4x4 blocks). Returns 0 for unknown formats.
inline int pixel_data_size(int width, int height, int format) {
  static const int bpp[] = {0, 8, 16, 16, 24, 16, 16, 32, 32, 96, 128, 16,
                            48, 64, 4, 4, 8, 8, 4, 4, 8, 4, 4, 8, 2};
  if (format < 1 || format > 24 || width <= 0 || height <= 0)
    return 0;
  if (format >= 14) {
    const int blocks = ((width + 3) / 4) * ((height + 3) / 4);
    return blocks * bpp[format] * 2;
  }
  return width * height * bpp[format] / 8;
}

// Classic Perlin gradient noise (reference permutation), grayscale.
// scale is the noise frequency in cycles across the image.
inline std::optional<Image> gen_image_perlin_noise(int width, int height,
                                                   int offset_x, int offset_y,
                                                   float scale,
                                                   ImageLimits limits = {}) {
  auto image = make_image(width, height, Color{0, 0, 0, 255}, limits);
  if (!image || scale <= 0.f)
    return std::nullopt;
  static const std::uint8_t perm_base[256] = {
      151, 160, 137, 91, 90, 15, 131, 13, 201, 95, 96, 53, 194, 233, 7, 225,
      140, 36, 103, 30, 69, 142, 8, 99, 37, 240, 21, 10, 23, 190, 6, 148,
      247, 120, 234, 75, 0, 26, 197, 62, 94, 252, 219, 203, 117, 35, 11, 32,
      57, 177, 33, 88, 237, 149, 56, 87, 174, 20, 125, 136, 171, 168, 68, 175,
      74, 165, 71, 134, 139, 48, 27, 166, 77, 146, 158, 231, 83, 111, 229, 122,
      60, 211, 133, 230, 220, 105, 92, 41, 55, 46, 245, 40, 244, 102, 143, 54,
      65, 25, 63, 161, 1, 216, 80, 73, 209, 76, 132, 187, 208, 89, 18, 169,
      200, 196, 135, 130, 116, 188, 159, 86, 164, 100, 109, 198, 173, 186, 3,
      64, 52, 217, 226, 250, 124, 123, 5, 202, 38, 147, 118, 126, 255, 82, 85,
      212, 207, 206, 59, 227, 47, 16, 58, 17, 182, 189, 28, 42, 223, 183, 170,
      213, 119, 248, 152, 2, 44, 154, 163, 70, 221, 153, 101, 155, 167, 43,
      172, 9, 129, 22, 39, 253, 19, 98, 108, 110, 79, 113, 224, 232, 178, 185,
      112, 104, 218, 246, 97, 228, 251, 34, 242, 193, 238, 210, 144, 12, 191,
      179, 162, 241, 81, 51, 145, 235, 249, 14, 239, 107, 49, 192, 214, 31,
      181, 199, 106, 157, 184, 84, 204, 176, 115, 121, 50, 45, 127, 4, 150, 254,
      138, 236, 205, 93, 222, 114, 67, 29, 24, 72, 243, 141, 128, 195, 78, 66,
      215, 61, 156, 180};
  const auto fade = [](float t) { return t * t * t * (t * (t * 6 - 15) + 10); };
  const auto grad = [](int hash, float x, float y) {
    switch (hash & 7) {
    case 0: return x + y;
    case 1: return x - y;
    case 2: return -x + y;
    case 3: return -x - y;
    case 4: return x;
    case 5: return -x;
    case 6: return y;
    default: return -y;
    }
  };
  const auto noise = [&](float x, float y) {
    const int xi = static_cast<int>(std::floor(x)) & 255;
    const int yi = static_cast<int>(std::floor(y)) & 255;
    const float xf = x - std::floor(x), yf = y - std::floor(y);
    const float u = fade(xf), v = fade(yf);
    const int aa = perm_base[(perm_base[xi] + yi) & 255];
    const int ab = perm_base[(perm_base[xi] + yi + 1) & 255];
    const int ba = perm_base[(perm_base[xi + 1] + yi) & 255];
    const int bb = perm_base[(perm_base[xi + 1] + yi + 1) & 255];
    const float x1 = grad(aa, xf, yf) + (grad(ba, xf - 1, yf) - grad(aa, xf, yf)) * u;
    const float x2 = grad(ab, xf, yf - 1) + (grad(bb, xf - 1, yf - 1) - grad(ab, xf, yf - 1)) * u;
    return x1 + (x2 - x1) * v;
  };
  for (int y = 0; y < height; y++)
    for (int x = 0; x < width; x++) {
      const float n = noise((x + offset_x) * scale / width * 8.f,
                            (y + offset_y) * scale / height * 8.f);
      const auto g = static_cast<std::uint8_t>(
          std::clamp(n * 0.5f + 0.5f, 0.f, 1.f) * 255.f);
      draw_pixel(*image, x, y, Color{g, g, g, 255});
    }
  return image;
}

inline std::span<const Color> load_image_colors(const Image &image) {
  return std::span<const Color>(
      reinterpret_cast<const Color *>(image.rgba.data()),
      image.rgba.size() / 4);
}
inline void unload_image_colors(std::span<const Color>) {}
inline OwnedTexture load_texture_from_pixels(std::span<const std::uint8_t> bytes,
                                             int width, int height,
                                             int format) {
  PixelFormat pf = PixelFormat::RGBA8;
  if (format == 1) pf = PixelFormat::Grayscale;
  else if (format == 2) pf = PixelFormat::GrayAlpha;
  else if (format == 4) pf = PixelFormat::RGB8;
  FormattedImage in{width, height, pf,
                    std::vector<std::uint8_t>(bytes.begin(), bytes.end())};
  auto image = image_from_formatted(in);
  return image ? texture_from_image(*image) : OwnedTexture{};
}
inline Image image_copy(const Image &image) { return image; }
inline std::optional<std::vector<std::uint8_t>>
export_image_to_memory(const Image &image, const char *format) {
  if (!image_valid(image) || !format)
    return std::nullopt;
  const std::string fmt(format);
  std::vector<std::uint8_t> out;
  const auto append = [](void *ctx, void *data, int size) {
    auto *vec = static_cast<std::vector<std::uint8_t> *>(ctx);
    const auto *bytes = static_cast<const std::uint8_t *>(data);
    vec->insert(vec->end(), bytes, bytes + size);
  };
  int ok = 0;
  if (fmt == ".png")
    ok = stbi_write_png_to_func(append, &out, image.width, image.height, 4,
                                image.rgba.data(), image.width * 4);
  else if (fmt == ".jpg" || fmt == ".jpeg")
    ok = stbi_write_jpg_to_func(append, &out, image.width, image.height, 4,
                                image.rgba.data(), 90);
  else if (fmt == ".bmp")
    ok = stbi_write_bmp_to_func(append, &out, image.width, image.height, 4,
                                image.rgba.data());
  else if (fmt == ".tga")
    ok = stbi_write_tga_to_func(append, &out, image.width, image.height, 4,
                                image.rgba.data());
  else if (fmt == ".qoi")
    return encode_image(image);
  else {
    log_error("export_image_to_memory: unsupported format '{}'", fmt);
    return std::nullopt;
  }
  return ok ? std::optional<std::vector<std::uint8_t>>{std::move(out)}
            : std::nullopt;
}

inline bool export_image(const Image &image,
                         const std::filesystem::path &path) {
  auto bytes = encode_image(image);
  if (!bytes)
    return false;
  std::ofstream file(path, std::ios::binary);
  if (!file) {
    log_warn("export_image: cannot open '{}'", path.string());
    return false;
  }
  file.write(reinterpret_cast<const char *>(bytes->data()),
             static_cast<std::streamsize>(bytes->size()));
  return static_cast<bool>(file);
}

} // namespace afterhours
