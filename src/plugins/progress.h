#pragma once

// A progress bar over a thing in the world, or on the HUD.
//
// The UI plugin's progress_bar is a widget in a layout; a work station, a
// trigger pad and a fishing meter want a bar at a rectangle or over an
// anchor, drawn this frame with no entity. One config, both doors, so the
// HUD bar and the world bar cannot drift apart visually.

#include <algorithm>
#include <cmath>
#include <optional>

#include "../drawing_helpers.h"
#include "world_label.h"

namespace afterhours::progress {

struct BarConfig {
  Color background{20, 24, 34, 220};
  Color fill{90, 200, 120, 255};
  Color border{230, 235, 245, 255};
  float radius = 6.f;
  float border_width = 2.f;
  float inset = 3.f;
  int segments = 0; // 0: continuous; n: n cells, for charges you count
};

inline void bar_2d(RectangleType rect, float pct,
                   const BarConfig &config = {}) {
  if (rect.width <= 0.f || rect.height <= 0.f || !std::isfinite(pct))
    return;
  pct = std::clamp(pct, 0.f, 1.f);
  draw_rectangle_rounded_px(rect, config.radius, config.background);
  const RectangleType inner{rect.x + config.inset, rect.y + config.inset,
                            std::max(0.f, rect.width - config.inset * 2),
                            std::max(0.f, rect.height - config.inset * 2)};
  if (config.segments > 1) {
    const float gap = 3.f;
    const float cell =
        (inner.width - gap * (config.segments - 1)) / config.segments;
    const int lit = static_cast<int>(std::round(pct * config.segments));
    for (int i = 0; i < lit; ++i)
      draw_rectangle_rounded_px(
          {inner.x + (cell + gap) * i, inner.y, cell, inner.height},
          std::max(0.f, config.radius - config.inset), config.fill);
  } else if (pct > 0.f) {
    draw_rectangle_rounded_px(
        {inner.x, inner.y, inner.width * pct, inner.height},
        std::max(0.f, config.radius - config.inset), config.fill);
  }
  if (config.border_width > 0.f)
    draw_rectangle_rounded_lines_px(rect, config.radius, config.border_width,
                                    config.border);
}

// Billboarded by projection, the same projection world labels use, so a bar
// and its label agree about where the thing is. Returns the screen rect it
// drew, or nothing when the anchor is behind the camera or off screen --
// the caller can skip its icon pass on the same answer.
inline std::optional<RectangleType>
bar_3d(const Camera3D &cam, Vector3Type anchor, Vector2Type size_px,
       float pct, float viewport_w, float viewport_h,
       const BarConfig &config = {}) {
  const auto p =
      project_world_label(cam, anchor, viewport_w, viewport_h, size_px);
  if (!p.visible)
    return std::nullopt;
  bar_2d(p.rect, pct, config);
  return p.rect;
}

} // namespace afterhours::progress
