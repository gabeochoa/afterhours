#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "pixel_history.h"

namespace afterhours::canvas {

using CanvasPoint = LassoPoint;

struct Brush {
  Pixel color{0, 0, 0, 255};
  float diameter = 5.f;
  bool erase = false;
};

inline Pixel blend_over(Pixel source, Pixel dest) {
  if (source.a == 255 || dest.a == 0)
    return source;
  if (source.a == 0)
    return dest;
  float sa = source.a / 255.f;
  float da = dest.a / 255.f;
  float out_a = sa + da * (1.f - sa);
  auto channel = [&](std::uint8_t s, std::uint8_t d) {
    return static_cast<std::uint8_t>(std::lround(
        (s * sa + d * da * (1.f - sa)) / out_a));
  };
  return {channel(source.r, dest.r), channel(source.g, dest.g),
          channel(source.b, dest.b),
          static_cast<std::uint8_t>(std::lround(out_a * 255.f))};
}

// Round stamps spaced from the distance the pointer covered, the way
// cartographer's graphite does it, so a fast stroke is a line rather than
// a row of dots. Coverage blends once per segment, or overlapping stamps
// would bead a translucent brush.
inline PixelRect dab_segment(PixelBuffer &buffer, CanvasPoint from,
                             CanvasPoint to, Brush brush) {
  if (!buffer.valid() || !std::isfinite(from.x) || !std::isfinite(from.y) ||
      !std::isfinite(to.x) || !std::isfinite(to.y) || brush.diameter <= 0.f)
    return {};
  if (!brush.erase && brush.color.a == 0)
    return {};
  float radius = std::max(brush.diameter * 0.5f, 0.8f);
  float dx = to.x - from.x;
  float dy = to.y - from.y;
  float length = std::hypot(dx, dy);
  float step = std::max(1.2f, radius * 0.55f);
  int count = std::max(1, static_cast<int>(std::ceil(length / step)));
  PixelRect bounds = rect_clipped(
      {static_cast<int>(std::floor(std::min(from.x, to.x) - radius - 1)),
       static_cast<int>(std::floor(std::min(from.y, to.y) - radius - 1)),
       static_cast<int>(std::ceil(std::abs(dx) + radius * 2 + 3)),
       static_cast<int>(std::ceil(std::abs(dy) + radius * 2 + 3))},
      buffer.width, buffer.height);
  if (bounds.empty())
    return {};
  std::vector<std::uint8_t> covered(
      static_cast<std::size_t>(bounds.width) * bounds.height, 0);
  for (int i = 0; i <= count; i++) {
    float t = static_cast<float>(i) / count;
    float cx = from.x + dx * t;
    float cy = from.y + dy * t;
    int x0 = std::max(bounds.x, static_cast<int>(std::floor(cx - radius - 1)));
    int x1 = std::min(bounds.x + bounds.width,
                      static_cast<int>(std::ceil(cx + radius + 1)));
    int y0 = std::max(bounds.y, static_cast<int>(std::floor(cy - radius - 1)));
    int y1 = std::min(bounds.y + bounds.height,
                      static_cast<int>(std::ceil(cy + radius + 1)));
    for (int y = y0; y < y1; y++)
      for (int x = x0; x < x1; x++)
        if (std::hypot(x + 0.5f - cx, y + 0.5f - cy) <= radius)
          covered[static_cast<std::size_t>(y - bounds.y) * bounds.width + x -
                  bounds.x] = 1;
  }
  int min_x = buffer.width, min_y = buffer.height, max_x = -1, max_y = -1;
  for (int y = bounds.y; y < bounds.y + bounds.height; y++) {
    for (int x = bounds.x; x < bounds.x + bounds.width; x++) {
      if (!covered[static_cast<std::size_t>(y - bounds.y) * bounds.width + x -
                   bounds.x])
        continue;
      buffer.set_pixel(x, y,
                       brush.erase ? Pixel{}
                                   : blend_over(brush.color, buffer.pixel(x, y)));
      min_x = std::min(min_x, x);
      min_y = std::min(min_y, y);
      max_x = std::max(max_x, x);
      max_y = std::max(max_y, y);
    }
  }
  if (max_x < 0)
    return {};
  return {min_x, min_y, max_x - min_x + 1, max_y - min_y + 1};
}

struct CanvasLayer {
  PixelBuffer pixels;
  bool visible = true;
  std::optional<PixelRect> dirty;
};

// One stroke, whoever is holding the pen. Cartographer runs this sequence
// twice, once for the mouse and once for the gamepad cursor; here both
// feed points into the same session, which also captures the raw points.
struct StrokeSession {
  Brush brush;
  int layer = 0;
  float smoothing = 0.3f;
  CanvasPoint last;
  CanvasPoint smoothed;
  std::vector<CanvasPoint> points;
};

struct RasterCanvas {
  std::vector<CanvasLayer> layers;
  int active_layer = 0;
  PixelHistory history;
  std::optional<StrokeSession> stroke;
  std::optional<LassoSelection> selection;
  int selection_layer = 0;

  RasterCanvas() = default;
  RasterCanvas(int width, int height, int layer_count = 1) {
    for (int i = 0; i < std::max(0, layer_count); i++)
      layers.push_back({PixelBuffer(width, height), true,
                        PixelRect{0, 0, width, height}});
    if (width <= 0 || height <= 0)
      layers.clear();
  }

  int width() const { return layers.empty() ? 0 : layers[0].pixels.width; }
  int height() const { return layers.empty() ? 0 : layers[0].pixels.height; }
  bool valid() const { return !layers.empty() && layers[0].pixels.valid(); }

  int add_layer() {
    if (!valid())
      return -1;
    layers.push_back({PixelBuffer(width(), height()), true,
                      PixelRect{0, 0, width(), height()}});
    return static_cast<int>(layers.size()) - 1;
  }
  bool set_active_layer(int layer) {
    if (layer < 0 || layer >= static_cast<int>(layers.size()) || stroke ||
        selection)
      return false;
    active_layer = layer;
    return true;
  }
  void mark_dirty(int layer, PixelRect rect) {
    rect = rect_clipped(rect, width(), height());
    if (rect.empty() || layer < 0 || layer >= static_cast<int>(layers.size()))
      return;
    auto &dirty = layers[layer].dirty;
    dirty = dirty ? rect_bounding(*dirty, rect) : rect;
  }

  bool begin_stroke(Brush brush, CanvasPoint point, float smoothing = 0.3f) {
    if (!valid() || stroke || selection || !finite(point))
      return false;
    if (!history.begin_edit(layers[active_layer].pixels, active_layer))
      return false;
    stroke = StrokeSession{brush, active_layer,
                           std::clamp(smoothing, 0.01f, 1.f), point, point,
                           {point}};
    mark_dirty(active_layer,
               dab_segment(layers[active_layer].pixels, point, point, brush));
    return true;
  }

  void extend_stroke(CanvasPoint point) {
    if (!stroke || !finite(point))
      return;
    stroke->points.push_back(point);
    stroke->smoothed.x += (point.x - stroke->smoothed.x) * stroke->smoothing;
    stroke->smoothed.y += (point.y - stroke->smoothed.y) * stroke->smoothing;
    mark_dirty(stroke->layer,
               dab_segment(layers[stroke->layer].pixels, stroke->last,
                           stroke->smoothed, stroke->brush));
    stroke->last = stroke->smoothed;
  }

  std::vector<CanvasPoint> end_stroke() {
    if (!stroke)
      return {};
    std::vector<CanvasPoint> points = std::move(stroke->points);
    int layer = stroke->layer;
    stroke.reset();
    if (auto rect = history.finish_edit(layers[layer].pixels))
      mark_dirty(layer, *rect);
    return points;
  }

  bool lift_selection(std::span<const CanvasPoint> loop) {
    if (!valid() || stroke || selection)
      return false;
    if (!history.begin_edit(layers[active_layer].pixels, active_layer))
      return false;
    selection = lift_lasso(layers[active_layer].pixels, loop);
    selection_layer = active_layer;
    if (!selection)
      history.finish_edit(layers[active_layer].pixels);
    return selection.has_value();
  }
  void move_selection(int offset_x, int offset_y) {
    if (selection)
      mark_dirty(selection_layer,
                 move_lasso(layers[selection_layer].pixels, *selection,
                            offset_x, offset_y));
  }
  void commit_selection() {
    if (!selection)
      return;
    mark_dirty(selection_layer,
               commit_lasso(layers[selection_layer].pixels, *selection,
                            selection->offset_x, selection->offset_y));
    selection.reset();
    if (auto rect = history.finish_edit(layers[selection_layer].pixels))
      mark_dirty(selection_layer, *rect);
  }
  void cancel_selection() {
    if (!selection)
      return;
    mark_dirty(selection_layer,
               cancel_lasso(layers[selection_layer].pixels, *selection));
    selection.reset();
    history.finish_edit(layers[selection_layer].pixels);
  }

  std::optional<AppliedPixelEdit> undo() {
    settle();
    const PixelPatch *patch = history.next_undo();
    if (!patch)
      return std::nullopt;
    auto applied = history.undo(layers[patch->layer].pixels);
    if (applied)
      mark_dirty(applied->layer, applied->rect);
    return applied;
  }
  std::optional<AppliedPixelEdit> redo() {
    settle();
    const PixelPatch *patch = history.next_redo();
    if (!patch)
      return std::nullopt;
    auto applied = history.redo(layers[patch->layer].pixels);
    if (applied)
      mark_dirty(applied->layer, applied->rect);
    return applied;
  }

  PixelBuffer flattened(Pixel background = {}) const {
    PixelBuffer out(width(), height(), background);
    for (const CanvasLayer &layer : layers) {
      if (!layer.visible)
        continue;
      for (int y = 0; y < height(); y++)
        for (int x = 0; x < width(); x++)
          if (Pixel p = layer.pixels.pixel(x, y); p.a != 0)
            out.set_pixel(x, y, blend_over(p, out.pixel(x, y)));
    }
    return out;
  }

private:
  static bool finite(CanvasPoint p) {
    return std::isfinite(p.x) && std::isfinite(p.y);
  }
  void settle() {
    if (stroke)
      end_stroke();
    if (selection)
      commit_selection();
  }
};

// Saved strokes in 0..1 coordinates, the signature-pad shape, replayed
// through the same session a live pointer uses. Non-finite points drop
// and the rest clamp, so a corrupt save can't paint off the pad.
inline int draw_normalized_strokes(
    RasterCanvas &canvas,
    std::span<const std::vector<std::pair<float, float>>> strokes,
    Brush brush) {
  int drawn = 0;
  for (const auto &saved : strokes) {
    std::vector<CanvasPoint> points;
    for (auto [x, y] : saved) {
      if (!std::isfinite(x) || !std::isfinite(y))
        continue;
      points.push_back({std::clamp(x, 0.f, 1.f) * (canvas.width() - 1),
                        std::clamp(y, 0.f, 1.f) * (canvas.height() - 1)});
    }
    if (points.empty() || !canvas.begin_stroke(brush, points[0], 1.f))
      continue;
    for (std::size_t i = 1; i < points.size(); i++)
      canvas.extend_stroke(points[i]);
    canvas.end_stroke();
    drawn++;
  }
  return drawn;
}

} // namespace afterhours::canvas
