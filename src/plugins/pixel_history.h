#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <optional>
#include <span>
#include <vector>

namespace afterhours::canvas {

struct Pixel {
  std::uint8_t r = 0;
  std::uint8_t g = 0;
  std::uint8_t b = 0;
  std::uint8_t a = 0;
  bool operator==(const Pixel &) const = default;
};

struct PixelRect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;

  bool empty() const { return width <= 0 || height <= 0; }
  bool contains(int px, int py) const {
    return px >= x && py >= y && px < x + width && py < y + height;
  }
  bool operator==(const PixelRect &) const = default;
};

inline PixelRect rect_bounding(PixelRect a, PixelRect b) {
  if (a.empty())
    return b;
  if (b.empty())
    return a;
  int x0 = std::min(a.x, b.x);
  int y0 = std::min(a.y, b.y);
  int x1 = std::max(a.x + a.width, b.x + b.width);
  int y1 = std::max(a.y + a.height, b.y + b.height);
  return {x0, y0, x1 - x0, y1 - y0};
}

inline PixelRect rect_clipped(PixelRect r, int width, int height) {
  int x0 = std::clamp(r.x, 0, width);
  int y0 = std::clamp(r.y, 0, height);
  int x1 = std::clamp(r.x + r.width, 0, width);
  int y1 = std::clamp(r.y + r.height, 0, height);
  if (x1 <= x0 || y1 <= y0)
    return {};
  return {x0, y0, x1 - x0, y1 - y0};
}

// Straight-alpha RGBA8, rows top to bottom, no padding.
struct PixelBuffer {
  int width = 0;
  int height = 0;
  std::vector<std::uint8_t> rgba;

  PixelBuffer() = default;
  PixelBuffer(int w, int h, Pixel fill = {}) {
    if (w <= 0 || h <= 0)
      return;
    width = w;
    height = h;
    rgba.resize(static_cast<std::size_t>(w) * h * 4);
    for (std::size_t i = 0; i < rgba.size(); i += 4) {
      rgba[i] = fill.r;
      rgba[i + 1] = fill.g;
      rgba[i + 2] = fill.b;
      rgba[i + 3] = fill.a;
    }
  }

  bool valid() const {
    return width > 0 && height > 0 &&
           rgba.size() == static_cast<std::size_t>(width) * height * 4;
  }
  Pixel pixel(int x, int y) const {
    if (!valid() || x < 0 || y < 0 || x >= width || y >= height)
      return {};
    const std::uint8_t *p = rgba.data() + offset(x, y);
    return {p[0], p[1], p[2], p[3]};
  }
  bool set_pixel(int x, int y, Pixel c) {
    if (!valid() || x < 0 || y < 0 || x >= width || y >= height)
      return false;
    std::uint8_t *p = rgba.data() + offset(x, y);
    p[0] = c.r;
    p[1] = c.g;
    p[2] = c.b;
    p[3] = c.a;
    return true;
  }
  std::size_t offset(int x, int y) const {
    return (static_cast<std::size_t>(y) * width + x) * 4;
  }
};

inline std::vector<std::uint8_t> copy_rect(const PixelBuffer &buffer,
                                           PixelRect rect) {
  rect = rect_clipped(rect, buffer.width, buffer.height);
  if (!buffer.valid() || rect.empty())
    return {};
  std::vector<std::uint8_t> out;
  out.reserve(static_cast<std::size_t>(rect.width) * rect.height * 4);
  for (int y = rect.y; y < rect.y + rect.height; y++) {
    const std::uint8_t *row = buffer.rgba.data() + buffer.offset(rect.x, y);
    out.insert(out.end(), row, row + static_cast<std::size_t>(rect.width) * 4);
  }
  return out;
}

inline bool paste_rect(PixelBuffer &buffer, PixelRect rect,
                       std::span<const std::uint8_t> rgba) {
  if (!buffer.valid() || rect.empty() ||
      rect_clipped(rect, buffer.width, buffer.height) != rect ||
      rgba.size() != static_cast<std::size_t>(rect.width) * rect.height * 4)
    return false;
  for (int y = 0; y < rect.height; y++) {
    std::memcpy(buffer.rgba.data() + buffer.offset(rect.x, rect.y + y),
                rgba.data() + static_cast<std::size_t>(y) * rect.width * 4,
                static_cast<std::size_t>(rect.width) * 4);
  }
  return true;
}

struct PixelPatch {
  int layer = 0;
  PixelRect rect;
  std::vector<std::uint8_t> before;
  std::vector<std::uint8_t> after;
};

struct AppliedPixelEdit {
  int layer = 0;
  PixelRect rect;
};

// Undo for raster edits. command_history.h knows nothing about pixels, so
// this stores only the changed rectangle of each edit, as a before/after
// pair. Cartographer proved the shape (map_history.cpp) by reading GPU
// layers back; here the buffer is already on the CPU.
struct PixelHistory {
  static constexpr std::size_t MAX_BYTES = 32u * 1024 * 1024;
  static constexpr std::size_t MAX_ENTRIES = 64;

  std::size_t max_bytes = MAX_BYTES;
  std::size_t max_entries = MAX_ENTRIES;
  std::deque<PixelPatch> undo_stack;
  std::deque<PixelPatch> redo_stack;

  bool edit_open() const { return open_gesture.has_value(); }
  std::optional<int> gesture_layer() const {
    return open_gesture ? std::optional{open_gesture->layer} : std::nullopt;
  }
  bool can_undo() const { return !undo_stack.empty() || edit_open(); }
  bool can_redo() const { return !redo_stack.empty(); }
  const PixelPatch *next_undo() const {
    return undo_stack.empty() ? nullptr : &undo_stack.back();
  }
  const PixelPatch *next_redo() const {
    return redo_stack.empty() ? nullptr : &redo_stack.back();
  }

  std::size_t bytes() const {
    std::size_t total = 0;
    for (const PixelPatch &p : undo_stack)
      total += sizeof(p) + p.before.capacity() + p.after.capacity();
    for (const PixelPatch &p : redo_stack)
      total += sizeof(p) + p.before.capacity() + p.after.capacity();
    return total;
  }

  // Snapshots the layer. A call while an edit is open does nothing, which
  // is what coalesces a drag: a slider or brush can report begin on every
  // frame and the whole gesture still lands as one undo step.
  bool begin_edit(const PixelBuffer &buffer, int layer = 0) {
    if (open_gesture || !buffer.valid())
      return false;
    open_gesture = Gesture{layer, buffer};
    return true;
  }

  std::optional<PixelRect> finish_edit(const PixelBuffer &buffer) {
    if (!open_gesture)
      return std::nullopt;
    Gesture gesture = std::move(*open_gesture);
    open_gesture.reset();
    if (!buffer.valid() || buffer.width != gesture.before.width ||
        buffer.height != gesture.before.height)
      return std::nullopt;
    PixelRect rect = changed_rect(gesture.before, buffer);
    if (rect.empty())
      return std::nullopt;
    undo_stack.push_back({gesture.layer, rect,
                          copy_rect(gesture.before, rect),
                          copy_rect(buffer, rect)});
    redo_stack.clear();
    while (undo_stack.size() > 1 &&
           (undo_stack.size() > max_entries || bytes() > max_bytes))
      undo_stack.pop_front();
    return rect;
  }

  // The caller passes the buffer for next_undo()->layer; the returned
  // rectangle is what a texture sync needs to re-upload.
  std::optional<AppliedPixelEdit> undo(PixelBuffer &buffer) {
    finish_edit(buffer);
    return apply(undo_stack, redo_stack, buffer, false);
  }
  std::optional<AppliedPixelEdit> redo(PixelBuffer &buffer) {
    finish_edit(buffer);
    return apply(redo_stack, undo_stack, buffer, true);
  }
  void clear() {
    open_gesture.reset();
    undo_stack.clear();
    redo_stack.clear();
  }

  static PixelRect changed_rect(const PixelBuffer &before,
                                const PixelBuffer &after) {
    if (!before.valid() || !after.valid() || before.width != after.width ||
        before.height != after.height)
      return {};
    int min_x = before.width, min_y = before.height, max_x = -1, max_y = -1;
    std::size_t row_bytes = static_cast<std::size_t>(before.width) * 4;
    for (int y = 0; y < before.height; y++) {
      const std::uint8_t *b = before.rgba.data() + y * row_bytes;
      const std::uint8_t *a = after.rgba.data() + y * row_bytes;
      if (std::memcmp(b, a, row_bytes) == 0)
        continue;
      for (int x = 0; x < before.width; x++) {
        if (std::memcmp(b + x * 4, a + x * 4, 4) == 0)
          continue;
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

private:
  struct Gesture {
    int layer = 0;
    PixelBuffer before;
  };
  std::optional<Gesture> open_gesture;

  static std::optional<AppliedPixelEdit>
  apply(std::deque<PixelPatch> &from, std::deque<PixelPatch> &to,
        PixelBuffer &buffer, bool is_redo) {
    if (from.empty())
      return std::nullopt;
    const PixelPatch &patch = from.back();
    if (!paste_rect(buffer, patch.rect,
                    is_redo ? patch.after : patch.before))
      return std::nullopt;
    AppliedPixelEdit applied{patch.layer, patch.rect};
    to.push_back(std::move(from.back()));
    from.pop_back();
    return applied;
  }
};

struct LassoPoint {
  float x = 0.f;
  float y = 0.f;
};

// Lifted ink plus the buffer it came from, with the ink cleared. Moves
// restamp from that base, so dragging back and forth never smears.
struct LassoSelection {
  PixelRect bounds;
  std::vector<std::uint8_t> inside;
  std::vector<std::uint8_t> pixels;
  PixelBuffer base;
  int offset_x = 0;
  int offset_y = 0;
  bool alive = false;

  bool contains(int x, int y) const {
    int col = x - bounds.x - offset_x;
    int row = y - bounds.y - offset_y;
    return alive && col >= 0 && row >= 0 && col < bounds.width &&
           row < bounds.height &&
           inside[static_cast<std::size_t>(row) * bounds.width + col] != 0;
  }
};

namespace detail {

inline std::vector<float> row_crossings(std::span<const LassoPoint> loop,
                                        float y) {
  std::vector<float> crossings;
  for (std::size_t i = 0; i < loop.size(); i++) {
    LassoPoint a = loop[i];
    LassoPoint b = loop[(i + 1) % loop.size()];
    if ((a.y <= y) == (b.y <= y))
      continue;
    float t = (y - a.y) / (b.y - a.y);
    crossings.push_back(a.x + t * (b.x - a.x));
  }
  std::sort(crossings.begin(), crossings.end());
  return crossings;
}

inline PixelRect stamp_lasso(PixelBuffer &buffer, LassoSelection &sel,
                             int offset_x, int offset_y) {
  if (!sel.alive || !buffer.valid() || buffer.width != sel.base.width ||
      buffer.height != sel.base.height)
    return {};
  offset_x = std::clamp(offset_x, -(sel.bounds.x + sel.bounds.width),
                        buffer.width - sel.bounds.x);
  offset_y = std::clamp(offset_y, -(sel.bounds.y + sel.bounds.height),
                        buffer.height - sel.bounds.y);
  if (offset_x == sel.offset_x && offset_y == sel.offset_y)
    return {};
  PixelRect old{sel.bounds.x + sel.offset_x, sel.bounds.y + sel.offset_y,
                sel.bounds.width, sel.bounds.height};
  PixelRect next{sel.bounds.x + offset_x, sel.bounds.y + offset_y,
                 sel.bounds.width, sel.bounds.height};
  PixelRect dirty = rect_clipped(rect_bounding(old, next), buffer.width,
                                 buffer.height);
  paste_rect(buffer, dirty, copy_rect(sel.base, dirty));
  for (int row = 0; row < sel.bounds.height; row++) {
    int y = next.y + row;
    if (y < 0 || y >= buffer.height)
      continue;
    for (int col = 0; col < sel.bounds.width; col++) {
      int x = next.x + col;
      std::size_t local =
          (static_cast<std::size_t>(row) * sel.bounds.width + col) * 4;
      if (x < 0 || x >= buffer.width || sel.pixels[local + 3] == 0)
        continue;
      std::memcpy(buffer.rgba.data() + buffer.offset(x, y),
                  sel.pixels.data() + local, 4);
    }
  }
  sel.offset_x = offset_x;
  sel.offset_y = offset_y;
  return dirty;
}

} // namespace detail

// Points are in buffer pixels. Only pixels with alpha lift, and a loop
// around empty space selects nothing. The buffer is unchanged until a move.
inline std::optional<LassoSelection>
lift_lasso(const PixelBuffer &buffer, std::span<const LassoPoint> loop) {
  if (!buffer.valid() || loop.size() < 3)
    return std::nullopt;
  for (LassoPoint p : loop)
    if (!std::isfinite(p.x) || !std::isfinite(p.y))
      return std::nullopt;
  float min_x = loop[0].x, max_x = min_x, min_y = loop[0].y, max_y = min_y;
  for (LassoPoint p : loop) {
    min_x = std::min(min_x, p.x);
    max_x = std::max(max_x, p.x);
    min_y = std::min(min_y, p.y);
    max_y = std::max(max_y, p.y);
  }
  int x0 = std::clamp(static_cast<int>(std::floor(min_x)), 0, buffer.width);
  int x1 = std::clamp(static_cast<int>(std::ceil(max_x)), 0, buffer.width);
  int y0 = std::clamp(static_cast<int>(std::floor(min_y)), 0, buffer.height);
  int y1 = std::clamp(static_cast<int>(std::ceil(max_y)), 0, buffer.height);
  if (x1 <= x0 || y1 <= y0)
    return std::nullopt;

  LassoSelection sel;
  sel.bounds = {x0, y0, x1 - x0, y1 - y0};
  sel.inside.assign(static_cast<std::size_t>(sel.bounds.width) *
                        sel.bounds.height,
                    0);
  for (int row = 0; row < sel.bounds.height; row++) {
    std::vector<float> crossings =
        detail::row_crossings(loop, sel.bounds.y + row + 0.5f);
    for (std::size_t i = 0; i + 1 < crossings.size(); i += 2) {
      int from = std::max(static_cast<int>(std::ceil(crossings[i] - 0.5f)), x0);
      int to =
          std::min(static_cast<int>(std::ceil(crossings[i + 1] - 0.5f)), x1);
      for (int x = from; x < to; x++)
        sel.inside[static_cast<std::size_t>(row) * sel.bounds.width + x - x0] =
            1;
    }
  }
  sel.pixels.assign(sel.inside.size() * 4, 0);
  sel.base = buffer;
  bool has_ink = false;
  for (int row = 0; row < sel.bounds.height; row++) {
    for (int col = 0; col < sel.bounds.width; col++) {
      std::size_t local = static_cast<std::size_t>(row) * sel.bounds.width + col;
      int x = x0 + col, y = y0 + row;
      if (!sel.inside[local] || buffer.pixel(x, y).a == 0)
        continue;
      std::memcpy(sel.pixels.data() + local * 4,
                  buffer.rgba.data() + buffer.offset(x, y), 4);
      sel.base.set_pixel(x, y, {});
      has_ink = true;
    }
  }
  if (!has_ink)
    return std::nullopt;
  sel.alive = true;
  return sel;
}

// Offsets may carry the selection partly or wholly off the buffer; the
// part outside clips, where cartographer clamped the whole selection in.
inline PixelRect move_lasso(PixelBuffer &buffer, LassoSelection &sel,
                            int offset_x, int offset_y) {
  return detail::stamp_lasso(buffer, sel, offset_x, offset_y);
}

inline PixelRect commit_lasso(PixelBuffer &buffer, LassoSelection &sel,
                              int offset_x, int offset_y) {
  PixelRect dirty = detail::stamp_lasso(buffer, sel, offset_x, offset_y);
  sel.alive = false;
  return dirty;
}

inline PixelRect cancel_lasso(PixelBuffer &buffer, LassoSelection &sel) {
  PixelRect dirty = detail::stamp_lasso(buffer, sel, 0, 0);
  sel.alive = false;
  return dirty;
}

} // namespace afterhours::canvas
