#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

#include "../image.h"
#include "raster_canvas.h"

namespace afterhours::canvas {

struct CanvasSync {
  int full_uploads = 0;
  int rect_uploads = 0;
  std::size_t bytes_uploaded = 0;
  bool ok = true;
};

// One texture per layer. A layer uploads whole the first time and after
// that only its dirty rectangle, through the rect form of
// update_texture_rgba the backends already ship. Raylib writes that
// rectangle on the GPU; sokol merges it into a full update internally,
// and the none backend refuses, leaving the layer dirty.
struct CanvasTextures {
  std::vector<OwnedTexture> layers;

  CanvasSync sync(RasterCanvas &canvas) {
    CanvasSync result;
    if (layers.size() < canvas.layers.size())
      layers.resize(canvas.layers.size());
    for (std::size_t i = 0; i < canvas.layers.size(); i++) {
      CanvasLayer &layer = canvas.layers[i];
      OwnedTexture &texture = layers[i];
      if (!texture.valid() || texture.width() != canvas.width() ||
          texture.height() != canvas.height()) {
        texture = OwnedTexture::from_rgba(layer.pixels.rgba, canvas.width(),
                                          canvas.height());
        if (!texture.valid()) {
          result.ok = false;
          continue;
        }
        result.full_uploads++;
        result.bytes_uploaded += layer.pixels.rgba.size();
        layer.dirty.reset();
        continue;
      }
      if (!layer.dirty)
        continue;
      PixelRect rect = *layer.dirty;
      std::vector<std::uint8_t> patch = copy_rect(layer.pixels, rect);
      if (!texture.update(patch, RectangleType{static_cast<float>(rect.x),
                                               static_cast<float>(rect.y),
                                               static_cast<float>(rect.width),
                                               static_cast<float>(rect.height)})) {
        result.ok = false;
        continue;
      }
      result.rect_uploads++;
      result.bytes_uploaded += patch.size();
      layer.dirty.reset();
    }
    return result;
  }

  void draw(const RasterCanvas &canvas, float x = 0.f, float y = 0.f,
            Color tint = Color{255, 255, 255, 255}) const {
    for (std::size_t i = 0; i < canvas.layers.size() && i < layers.size(); i++)
      if (canvas.layers[i].visible && layers[i].valid())
        draw_texture(layers[i].handle, x, y, tint);
  }
};

inline Image flattened_image(const RasterCanvas &canvas,
                             Pixel background = {}) {
  PixelBuffer flat = canvas.flattened(background);
  return {flat.width, flat.height, std::move(flat.rgba)};
}

inline std::optional<std::vector<std::uint8_t>>
canvas_png_bytes(const RasterCanvas &canvas, Pixel background = {}) {
  return encode_image(flattened_image(canvas, background));
}

inline bool export_canvas_png(const RasterCanvas &canvas,
                              const std::filesystem::path &path,
                              Pixel background = {}) {
  return export_image(flattened_image(canvas, background), path);
}

} // namespace afterhours::canvas
