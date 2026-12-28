#pragma once

// Content clipped to a rounded rectangle.
//
// A scissor is a rectangle, so a card's fill could be rounded and its
// children could not: the tab strip, a scrolled transcript and an image
// that reaches the edge all drew square straight through the corners, and
// the shell fixed it backwards by repainting the backdrop over the corner
// squares afterwards, a point at a time, erasing whatever shadow fell
// there and working only where the caller could name what was underneath.
//
// The content draws into an offscreen target the size of the card and is
// composited back as one rounded fan. That is a pass per clipped subtree,
// and it is worth saying what it buys over a stencil: text, images, custom
// draw callbacks and nested clips all come along without a second pipeline
// for each, which is where a stencil in this library actually ends up --
// sokol_gl's pipelines, fontstash's own, and raylib's batch would each need
// a stencil twin. Targets are pooled by size, so a shell of cards at steady
// state creates none.
//
// A clipped subtree is a layer, the way CSS overflow is: it paints in its
// container's place, in its own order inside. A descendant that asked for a
// render layer above something outside the card stays inside the card,
// because the alternative is content that escapes the clip it declared.

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "offscreen_layer.h"
#include "rounded_rect.h"
#include "warn_once.h"

namespace afterhours {

struct RoundedClipShape {
  RectangleType rect{};
  float radius = 0.f;
  std::bitset<4> corners = std::bitset<4>().set();
  int segments = 12;
  // Four radii and a curve, when the widget named them. The single
  // radius above stays what a legacy caller said, byte for byte.
  std::optional<CornerShape> corner_shape;
  // Layout to the space content paints in. Identity keeps the legacy
  // route exactly; a matrix shape keeps its layout rect and corners.
  Transform2D transform;
  std::array<ClipMask, 4> masks{};
  int mask_count = 0;
  [[nodiscard]] RectangleType bounds() const {
    return transform.is_identity() ? rect : transform.bounds(rect);
  }
  [[nodiscard]] std::vector<Vector2Type> perimeter() const {
    auto points = corner_shape
                      ? rounded_rect::perimeter(rect, *corner_shape, segments)
                      : rounded_rect::perimeter(rect, radius, corners,
                                                segments);
    // Clip insets are layout rectangles. Glass needs them applied to
    // its fan; content clips already have masked pixels, so applying
    // the same hard edge here changes nothing for them.
    for (int m = 0; m < mask_count; ++m) {
      const RectangleType box = masks[m].rect;
      const auto clip_edge = [&](auto inside, auto crossing) {
        std::vector<Vector2Type> next;
        for (size_t i = 0; i < points.size(); ++i) {
          const Vector2Type a = points[i];
          const Vector2Type b = points[(i + 1) % points.size()];
          if (inside(a))
            next.push_back(a);
          if (inside(a) != inside(b))
            next.push_back(crossing(a, b));
        }
        points = std::move(next);
      };
      clip_edge([&](Vector2Type p) { return p.x >= box.x; },
                [&](Vector2Type a, Vector2Type b) {
                  const float s = (box.x - a.x) / (b.x - a.x);
                  return Vector2Type{box.x, a.y + (b.y - a.y) * s};
                });
      clip_edge([&](Vector2Type p) { return p.x <= box.x + box.width; },
                [&](Vector2Type a, Vector2Type b) {
                  const float x = box.x + box.width;
                  const float s = (x - a.x) / (b.x - a.x);
                  return Vector2Type{x, a.y + (b.y - a.y) * s};
                });
      clip_edge([&](Vector2Type p) { return p.y >= box.y; },
                [&](Vector2Type a, Vector2Type b) {
                  const float s = (box.y - a.y) / (b.y - a.y);
                  return Vector2Type{a.x + (b.x - a.x) * s, box.y};
                });
      clip_edge([&](Vector2Type p) { return p.y <= box.y + box.height; },
                [&](Vector2Type a, Vector2Type b) {
                  const float y = box.y + box.height;
                  const float s = (y - a.y) / (b.y - a.y);
                  return Vector2Type{a.x + (b.x - a.x) * s, y};
                });
      if (points.empty())
        return points;
    }
    if (!transform.is_identity())
      for (auto &p : points)
        p = transform.map(p);
    return points;
  }
  [[nodiscard]] bool contains(Vector2Type point) const {
    if (!transform.is_identity()) {
      const auto inv = transform.inverse();
      if (!inv)
        return false;
      const auto local = inv->try_map(point);
      if (!local)
        return false;
      point = *local;
    }
    for (int m = 0; m < mask_count; ++m) {
      const RectangleType box = masks[m].rect;
      if (point.x < box.x || point.y < box.y ||
          point.x > box.x + box.width || point.y > box.y + box.height)
        return false;
    }
    return corner_shape
               ? rounded_rect::contains(rect, *corner_shape, point.x, point.y)
               : rounded_rect::contains(rect, radius, corners, point.x,
                                        point.y);
  }
};

namespace rounded_clip_detail {

struct Target {
  OffscreenLayer layer;
  int width = 0;
  int height = 0;
  bool in_use = false;
};

inline std::vector<std::unique_ptr<Target>> &pool() {
  static std::vector<std::unique_ptr<Target>> targets;
  static std::uint64_t epoch = graphics::context_epoch();
  if (epoch != graphics::context_epoch()) {
    // The context that owned these died at shutdown. Forget the handles
    // rather than asking a new context to delete another one's textures.
    for (auto &target : targets)
      target->layer.loaded = false;
    targets.clear();
    epoch = graphics::context_epoch();
  }
  return targets;
}

inline Target *acquire(int width, int height) {
  for (auto &target : pool())
    if (!target->in_use && target->width == width && target->height == height) {
      target->in_use = true;
      return target.get();
    }
  // A resize drag walks through sizes; keep the recent ones and let the
  // rest go rather than holding every card the window has ever been.
  while (pool().size() >= 24) {
    const auto stale = std::find_if(pool().begin(), pool().end(),
                                    [](const auto &t) { return !t->in_use; });
    if (stale == pool().end())
      break;
    pool().erase(stale);
  }
  auto target = std::make_unique<Target>();
  target->width = width;
  target->height = height;
  target->layer.resize(width, height);
  if (!target->layer.loaded)
    return nullptr;
  target->in_use = true;
  pool().push_back(std::move(target));
  return pool().back().get();
}

} // namespace rounded_clip_detail

// Targets the pool is holding, for a test that wants to prove steady state
// creates none.
inline size_t rounded_clip_target_count() {
  return rounded_clip_detail::pool().size();
}

// Drop the pooled targets now, while the context that owns them is still
// up. Shutdown without this is safe, but the handles are then only
// forgotten, which is a worse habit to teach an app that reinitialises.
inline void clear_rounded_clip_targets() {
  auto &targets = rounded_clip_detail::pool();
  std::erase_if(targets, [](const auto &t) { return !t->in_use; });
}

struct RoundedClipScope {
  explicit RoundedClipScope(RoundedClipShape shape) : clip_shape(shape) {
    if (!(shape.rect.width > 0.f) || !(shape.rect.height > 0.f) ||
        (shape.corner_shape ? !shape.corner_shape->radii.any()
                            : shape.radius <= 0.f || shape.corners.none()))
      return;
    if (!offscreen_detour_available()) {
      // Straight into a swapchain. Ask for the library-owned frame and
      // draw this one square rather than presenting a partial frame to
      // get a rounded corner.
      graphics::require_readable_frame();
      warn_once(0, "rounded clip in a swapchain pass: this frame draws "
                   "square, and the frame is readable from the next one "
                   "(Config::readable_frame avoids the first frame)");
      return;
    }
    scale = std::clamp(current_target_scale(), 1.f, 4.f);
    target_bounds = shape.bounds();
    origin = {std::floor(target_bounds.x), std::floor(target_bounds.y)};
    const float logical_w =
        std::ceil(target_bounds.x + target_bounds.width) - origin.x;
    const float logical_h =
        std::ceil(target_bounds.y + target_bounds.height) - origin.y;
    const int width = std::max(1, static_cast<int>(std::ceil(logical_w * scale)));
    const int height = std::max(1, static_cast<int>(std::ceil(logical_h * scale)));
    target = rounded_clip_detail::acquire(width, height);
    if (!target)
      return;
    saved_scissor = draw_transform_detail::scissor();
    if (saved_scissor)
      end_scissor_mode();
    target->layer.begin();
    if (!target->layer.active()) {
      target->in_use = false;
      target = nullptr;
      restore_scissor();
      return;
    }
    is_active = true;
    push_draw_transform(scale, -origin.x, -origin.y);
  }

  ~RoundedClipScope() { end(); }
  RoundedClipScope(const RoundedClipScope &) = delete;
  RoundedClipScope &operator=(const RoundedClipScope &) = delete;

  [[nodiscard]] bool active() const { return is_active; }

  void end() {
    if (!is_active)
      return;
    is_active = false;
    pop_draw_transform();
    target->layer.end();
    resume_draw_transform();
    restore_scissor();
    // Premultiplied, as OffscreenLayer::composite is: the content
    // accumulated alpha in a transparent target, and straight-alpha
    // compositing would square it and darken every translucent edge.
    {
      blend_scope premultiplied(blend::Mode::AlphaPremultiply);
      const RectangleType src{(target_bounds.x - origin.x) * scale,
                              (target_bounds.y - origin.y) * scale,
                              target_bounds.width * scale,
                              target_bounds.height * scale};
      if (!clip_shape.transform.is_identity())
        draw_render_texture_polygon(target->layer.rt, src, target_bounds,
                                    clip_shape.perimeter(),
                                    Color{255, 255, 255, 255});
      else if (clip_shape.corner_shape)
        draw_render_texture_rounded(target->layer.rt, src, clip_shape.rect,
                                    *clip_shape.corner_shape,
                                    Color{255, 255, 255, 255},
                                    clip_shape.segments);
      else
        draw_render_texture_rounded(target->layer.rt, src, clip_shape.rect,
                                    clip_shape.radius, clip_shape.corners,
                                    Color{255, 255, 255, 255},
                                    clip_shape.segments);
    }
    target->in_use = false;
    target = nullptr;
  }

private:
  void restore_scissor() {
    if (saved_scissor)
      begin_scissor_mode((*saved_scissor)[0], (*saved_scissor)[1], (*saved_scissor)[2],
                         (*saved_scissor)[3]);
  }

  RoundedClipShape clip_shape;
  std::optional<std::array<int, 4>> saved_scissor;
  Vector2Type origin{};
  RectangleType target_bounds{};
  float scale = 1.f;
  rounded_clip_detail::Target *target = nullptr;
  bool is_active = false;
};

template <typename Draw>
inline bool with_rounded_clip(RoundedClipShape shape, Draw &&draw) {
  RoundedClipScope clip(shape);
  if (!clip.active()) {
    // No target to be had: the content still draws, square, rather than
    // not at all. A card with wrong corners beats a missing transcript.
    draw();
    return false;
  }
  draw();
  clip.end();
  return true;
}

} // namespace afterhours
