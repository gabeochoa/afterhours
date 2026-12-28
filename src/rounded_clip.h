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
  explicit RoundedClipScope(RoundedClipShape shape) : shape_(shape) {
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
    scale_ = std::clamp(current_target_scale(), 1.f, 4.f);
    origin_ = {std::floor(shape.rect.x), std::floor(shape.rect.y)};
    const float logical_w = std::ceil(shape.rect.x + shape.rect.width) - origin_.x;
    const float logical_h = std::ceil(shape.rect.y + shape.rect.height) - origin_.y;
    const int width = std::max(1, static_cast<int>(std::ceil(logical_w * scale_)));
    const int height = std::max(1, static_cast<int>(std::ceil(logical_h * scale_)));
    target_ = rounded_clip_detail::acquire(width, height);
    if (!target_)
      return;
    scissor_ = draw_transform_detail::scissor();
    if (scissor_)
      end_scissor_mode();
    target_->layer.begin();
    if (!target_->layer.active()) {
      target_->in_use = false;
      target_ = nullptr;
      restore_scissor();
      return;
    }
    active_ = true;
    push_draw_transform(scale_, -origin_.x, -origin_.y);
  }

  ~RoundedClipScope() { end(); }
  RoundedClipScope(const RoundedClipScope &) = delete;
  RoundedClipScope &operator=(const RoundedClipScope &) = delete;

  [[nodiscard]] bool active() const { return active_; }

  void end() {
    if (!active_)
      return;
    active_ = false;
    pop_draw_transform();
    target_->layer.end();
    resume_draw_transform();
    restore_scissor();
    // Premultiplied, as OffscreenLayer::composite is: the content
    // accumulated alpha in a transparent target, and straight-alpha
    // compositing would square it and darken every translucent edge.
    {
      blend_scope premultiplied(blend::Mode::AlphaPremultiply);
      const RectangleType src{(shape_.rect.x - origin_.x) * scale_,
                              (shape_.rect.y - origin_.y) * scale_,
                              shape_.rect.width * scale_,
                              shape_.rect.height * scale_};
      if (shape_.corner_shape)
        draw_render_texture_rounded(target_->layer.rt, src, shape_.rect,
                                    *shape_.corner_shape,
                                    Color{255, 255, 255, 255},
                                    shape_.segments);
      else
        draw_render_texture_rounded(target_->layer.rt, src, shape_.rect,
                                    shape_.radius, shape_.corners,
                                    Color{255, 255, 255, 255},
                                    shape_.segments);
    }
    target_->in_use = false;
    target_ = nullptr;
  }

private:
  void restore_scissor() {
    if (scissor_)
      begin_scissor_mode((*scissor_)[0], (*scissor_)[1], (*scissor_)[2],
                         (*scissor_)[3]);
  }

  RoundedClipShape shape_;
  std::optional<std::array<int, 4>> scissor_;
  Vector2Type origin_{};
  float scale_ = 1.f;
  rounded_clip_detail::Target *target_ = nullptr;
  bool active_ = false;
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
