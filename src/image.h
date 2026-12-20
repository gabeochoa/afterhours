#pragma once

#include "config.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

#include "drawing_helpers.h"
#include "logging.h"

// CPU images, declared. Decoding, encoding, the pixel operations, the
// generators and the texture bridges are bodies in image_impl.h, and
// stb_image is only ever included there, so a compiled unit does not
// parse a decoder to name an Image. Per-pixel access stays inline --
// pixel(), try_pixel(), draw_pixel() and image_valid() are what a
// game's own pixel loop is made of -- with the format table and the
// thin overloads.
//
// Who implements stb is in src/lib/stb_image.cpp: raylib's own library,
// the sokol implementation unit, or that one library unit, and in
// header-only mode the AFTERHOURS_STB_IMAGE_IMPLEMENTATION spelling
// in image_impl.h, as before.

namespace afterhours {

struct ImageSize {
  int width = 0;
  int height = 0;
};

struct ImageLimits {
  int max_dimension = 16384;
  std::size_t max_bytes = std::size_t{256} << 20;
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

std::optional<ImageSize>
image_size(std::span<const std::uint8_t> encoded);

std::optional<Image> decode_image(std::span<const std::uint8_t> encoded,
                                  ImageLimits limits = {});

std::optional<ImageSize> image_size(const std::filesystem::path &path);

std::optional<Image> load_image(const std::filesystem::path &path,
                                ImageLimits limits = {});

std::optional<Image> make_image(int width, int height, Color color,
                                ImageLimits limits = {});

// CPU-side filled rectangle for procedural test cards and baked masks.
// Clipped to the image; partially or fully off-image rects are safe.
void draw_rectangle(Image &image, RectangleType rect, Color color);

inline void draw_rectangle(Image &image, int x, int y, int width, int height,
                           Color color) {
  draw_rectangle(image,
                 RectangleType{static_cast<float>(x), static_cast<float>(y),
                               static_cast<float>(width),
                               static_cast<float>(height)},
                 color);
}

std::optional<std::vector<std::uint8_t>>
encode_image(const Image &image);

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

void draw_rectangle_lines(Image &image, RectangleType rect,
                          float thickness, Color color);

void draw_circle(Image &image, int cx, int cy, float radius,
                 Color color);

void draw_circle_lines(Image &image, int cx, int cy, float radius,
                       Color color);

void draw_line_ex(Image &image, Vector2Type p1, Vector2Type p2,
                  float thickness, Color color);

void flip_vertical(Image &image);

void flip_horizontal(Image &image);

void color_replace(Image &image, Color from, Color to);

void color_grayscale(Image &image);

void color_invert(Image &image);

void color_tint(Image &image, Color tint);

// Contrast in raylib's -100..100 convention.
void color_contrast(Image &image, float contrast);

void color_brightness(Image &image, int delta);

bool crop(Image &image, RectangleType rect);

std::optional<Image> from_image(const Image &image, RectangleType rect);

bool resize(Image &image, int new_width, int new_height,
            ImageLimits limits = {});

bool resize_nn(Image &image, int new_width, int new_height,
               ImageLimits limits = {});

inline std::optional<Image> gen_image_color(int width, int height, Color color,
                                            ImageLimits limits = {}) {
  return make_image(width, height, color, limits);
}

std::optional<Image> gen_image_checked(int width, int height,
                                       int checks_x, int checks_y,
                                       Color col1, Color col2,
                                       ImageLimits limits = {});

std::optional<Image> gen_image_gradient_radial(int width, int height,
                                               float density,
                                               Color inner, Color outer,
                                               ImageLimits limits = {});

// Deterministic value-noise fBm (afterhours' own noise; not raylib's
// Perlin permutation, so bytes differ from GenImagePerlinNoise).
std::optional<Image> gen_image_value_noise(int width, int height,
                                           int offset_x, int offset_y,
                                           float scale,
                                           ImageLimits limits = {});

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

std::optional<FormattedImage> convert_format(const Image &image,
                                             PixelFormat format);

std::optional<Image> image_from_formatted(const FormattedImage &in);

// Texture bridges. Texture -> image goes through read_texture_rgba, so it
// works on every backend with GPU readback; image -> texture uploads.
std::optional<Image>
image_from_texture(TextureType texture,
                   std::optional<RectangleType> rect = std::nullopt,
                   bool flip = false);

// Capture the last presented frame. Call after end_drawing: the
// readback waits for GPU completion of committed work.
std::optional<Image> image_from_screen();

inline OwnedTexture texture_from_image(
    const Image &image, int filter = TEXTURE_FILTER_BILINEAR) {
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
bool draw_text_ex(Image &image, Font font, const char *text,
                  Vector2Type position, float font_size,
                  float spacing, Color color);

// Byte size of w*h pixels in a raylib PixelFormat (1..23 in raylib's
// numbering: uncompressed formats scale by bytes/px, block-compressed
// formats by 4x4 blocks). Returns 0 for unknown formats.
int pixel_data_size(int width, int height, int format);

// Classic Perlin gradient noise (reference permutation), grayscale.
// scale is the noise frequency in cycles across the image.
std::optional<Image> gen_image_perlin_noise(int width, int height,
                                            int offset_x, int offset_y,
                                            float scale,
                                            ImageLimits limits = {});

inline std::span<const Color> load_image_colors(const Image &image) {
  return std::span<const Color>(
      reinterpret_cast<const Color *>(image.rgba.data()),
      image.rgba.size() / 4);
}
inline void unload_image_colors(std::span<const Color>) {}
OwnedTexture load_texture_from_pixels(std::span<const std::uint8_t> bytes,
                                      int width, int height,
                                      int format);
inline Image image_copy(const Image &image) { return image; }
std::optional<std::vector<std::uint8_t>>
export_image_to_memory(const Image &image, const char *format);

bool export_image(const Image &image,
                  const std::filesystem::path &path);

} // namespace afterhours

#ifndef AH_COMPILED
#include "image_impl.h"
#endif
