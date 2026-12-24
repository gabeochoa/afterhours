#pragma once

// The 2D juice a ball game hand-rolls: impact squash, an altitude
// shadow, and a marker for the thing that just left the screen.
//
// Pumpkin gap Y, deferred by the physics2d PR. blob_shadow.h already
// covers the 3D ground blob; this is the side-view half, over raw draw
// with no ECS, no textures, and no opinion about what a slime looks
// like. Every helper splits compute from draw, the way blob_shadow
// does, so geometry is testable on the recording backend and a game
// with its own art can take the numbers and ignore the triangles.

#include <algorithm>
#include <cmath>
#include <optional>

#include "../drawing_helpers.h"
#include "color.h"

namespace afterhours {

// Squash on impact, stretch on the way back, rest at exactly 1.
//
// Volume is preserved (scale_x = 1 / scale_y), because a squash that
// also shrinks reads as damage, not weight. The envelope is quadratic
// to zero at the end of the duration rather than an exponential that
// is still technically moving a minute later, and one full cosine
// period gives squash, stretch, and a smaller squash.
class ImpactSquash {
public:
  // strength is the fraction of height lost at impact (0.35 is a lot).
  // Retriggering mid-squash restarts: a second landing is a new impact,
  // and taking the max of two envelopes looks like neither.
  void trigger(float strength = 0.3f, float duration_seconds = 0.35f) {
    strength_ = std::clamp(strength, 0.f, 0.8f);
    duration_ = std::max(0.001f, duration_seconds);
    elapsed_ = 0.f;
    active_ = strength_ > 0.f;
  }

  void tick(float dt) {
    if (!active_ || !(dt > 0.f))
      return;
    elapsed_ += dt;
    if (elapsed_ >= duration_)
      active_ = false;
  }

  void clear() { active_ = false; }
  [[nodiscard]] bool active() const { return active_; }

  [[nodiscard]] Vector2Type scale() const {
    if (!active_)
      return {1.f, 1.f};
    const float t = std::clamp(elapsed_ / duration_, 0.f, 1.f);
    constexpr float tau = 6.283185307179586f;
    const float offset =
        strength_ * (1.f - t) * (1.f - t) * std::cos(tau * t);
    const float scale_y = std::clamp(1.f - offset, 0.2f, 1.8f);
    return {1.f / scale_y, scale_y};
  }

  // The rect to draw in, anchored at its bottom centre: feet stay on
  // the ground while the body deforms. A centre anchor sinks a
  // squashing character through the floor, which is the bug every
  // first version of this helper ships.
  [[nodiscard]] RectangleType apply(RectangleType rect) const {
    const Vector2Type s = scale();
    const float width = rect.width * s.x;
    const float height = rect.height * s.y;
    return {rect.x + (rect.width - width) * 0.5f,
            rect.y + rect.height - height, width, height};
  }

private:
  float strength_ = 0.f;
  float duration_ = 0.35f;
  float elapsed_ = 0.f;
  bool active_ = false;
};

struct AltitudeShadowConfig {
  float base_alpha = 0.35f;   // at the ground
  float max_altitude = 320.f; // at/above this the shadow is gone
  float radius_growth = 0.6f; // fractional spread at max altitude
  float flatness = 0.28f;     // vertical radius as a fraction of horizontal
  Color color = {0, 0, 0, 255};
  int rings = 8;
};

struct AltitudeShadow {
  Vector2Type center{};
  float radius_x = 0.f;
  float radius_y = 0.f;
  float altitude = 0.f;
  float alpha = 0.f;
  [[nodiscard]] bool visible() const {
    return alpha > 0.f && radius_x > 0.f && radius_y > 0.f;
  }
};

// Side view: y grows down, so altitude is ground_y - object_y. The
// shadow stays under the object's x and on the ground, spreads and
// fades as it rises, and is gone at max_altitude rather than lingering
// as a one-pixel smudge that still draws.
[[nodiscard]] inline AltitudeShadow
compute_altitude_shadow_2d(Vector2Type object, float ground_y,
                           float footprint_radius,
                           const AltitudeShadowConfig &cfg = {}) {
  AltitudeShadow out;
  out.altitude = std::max(0.f, ground_y - object.y);
  out.center = {object.x, ground_y};
  const float t = cfg.max_altitude > 0.f
                      ? std::clamp(out.altitude / cfg.max_altitude, 0.f, 1.f)
                      : (out.altitude > 0.f ? 1.f : 0.f);
  out.radius_x =
      std::max(0.f, footprint_radius) * (1.f + t * cfg.radius_growth);
  out.radius_y = out.radius_x * std::clamp(cfg.flatness, 0.f, 1.f);
  out.alpha = std::clamp(cfg.base_alpha, 0.f, 1.f) * (1.f - t);
  return out;
}

namespace juice_2d_detail {
// Triangles, not draw_ellipse: that takes an int centre and is a loud
// not-implemented stub on the recording backend, so a shadow built on
// it could be neither sub-pixel nor tested.
inline void draw_ellipse_triangles(Vector2Type center, float radius_x,
                                   float radius_y, Color color,
                                   int segments = 24) {
  constexpr float tau = 6.283185307179586f;
  const int count = std::max(6, segments);
  for (int i = 0; i < count; ++i) {
    const float a = tau * static_cast<float>(i) / static_cast<float>(count);
    const float b =
        tau * static_cast<float>(i + 1) / static_cast<float>(count);
    draw_triangle(
        center,
        {center.x + std::cos(a) * radius_x,
         center.y + std::sin(a) * radius_y},
        {center.x + std::cos(b) * radius_x,
         center.y + std::sin(b) * radius_y},
        color);
  }
}
} // namespace juice_2d_detail

inline void draw_altitude_shadow_2d(const AltitudeShadow &shadow,
                                    const AltitudeShadowConfig &cfg = {}) {
  if (!shadow.visible())
    return;
  const int rings = std::max(1, cfg.rings);
  const auto alpha = static_cast<unsigned char>(
      std::clamp(shadow.alpha / static_cast<float>(rings), 0.f, 1.f) * 255.f);
  if (alpha == 0)
    return;
  const Color color = colors::set_opacity(cfg.color, alpha);
  for (int i = rings; i >= 1; --i) {
    const float f = static_cast<float>(i) / static_cast<float>(rings);
    juice_2d_detail::draw_ellipse_triangles(
        shadow.center, shadow.radius_x * f, shadow.radius_y * f, color);
  }
}

inline void draw_altitude_shadow_2d(Vector2Type object, float ground_y,
                                    float footprint_radius,
                                    const AltitudeShadowConfig &cfg = {}) {
  draw_altitude_shadow_2d(
      compute_altitude_shadow_2d(object, ground_y, footprint_radius, cfg),
      cfg);
}

struct OffscreenMarker {
  Vector2Type position{};  // on the inset viewport edge
  Vector2Type direction{}; // unit, from the marker toward the target
  Vector2Type tip{};
  Vector2Type left{};
  Vector2Type right{};
  float distance = 0.f; // how far outside, for scaling or a label
};

// Where to draw "it's over there", or nullopt when the target is on
// screen. The marker sits on the viewport inset by margin, clamped per
// axis so a ball above and slightly right gets a marker at the top
// above where it will come down, not one slid to a corner by a ray
// from the screen centre. The triangle points along the real direction
// to the target, so a corner marker points diagonally.
[[nodiscard]] inline std::optional<OffscreenMarker>
compute_offscreen_edge_marker(Vector2Type target, RectangleType viewport,
                              float margin = 24.f, float size = 14.f) {
  if (viewport.width <= 0.f || viewport.height <= 0.f)
    return std::nullopt;
  if (target.x >= viewport.x && target.x <= viewport.x + viewport.width &&
      target.y >= viewport.y && target.y <= viewport.y + viewport.height)
    return std::nullopt;

  const float inset_x = std::clamp(margin, 0.f, viewport.width * 0.5f);
  const float inset_y = std::clamp(margin, 0.f, viewport.height * 0.5f);
  OffscreenMarker marker;
  marker.position = {
      std::clamp(target.x, viewport.x + inset_x,
                 viewport.x + viewport.width - inset_x),
      std::clamp(target.y, viewport.y + inset_y,
                 viewport.y + viewport.height - inset_y)};
  const Vector2Type delta{target.x - marker.position.x,
                          target.y - marker.position.y};
  marker.distance = std::sqrt(delta.x * delta.x + delta.y * delta.y);
  if (marker.distance <= 0.f)
    return std::nullopt;
  marker.direction = {delta.x / marker.distance, delta.y / marker.distance};

  const float half = std::max(0.f, size) * 0.5f;
  const Vector2Type side{-marker.direction.y, marker.direction.x};
  marker.tip = {marker.position.x + marker.direction.x * size,
                marker.position.y + marker.direction.y * size};
  marker.left = {marker.position.x + side.x * half,
                 marker.position.y + side.y * half};
  marker.right = {marker.position.x - side.x * half,
                  marker.position.y - side.y * half};
  return marker;
}

inline void draw_offscreen_edge_marker(const OffscreenMarker &marker,
                                       Color color) {
  draw_triangle(marker.tip, marker.left, marker.right, color);
}

// True when a marker was drawn, so a caller can add its own label only
// then.
inline bool draw_offscreen_edge_marker(Vector2Type target,
                                       RectangleType viewport, Color color,
                                       float margin = 24.f,
                                       float size = 14.f) {
  const auto marker =
      compute_offscreen_edge_marker(target, viewport, margin, size);
  if (!marker)
    return false;
  draw_offscreen_edge_marker(*marker, color);
  return true;
}

} // namespace afterhours
