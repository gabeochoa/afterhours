#pragma once
// Resolved pixels from the content origin; layout already applied padding.

#include <algorithm>

#include "../rendering.h"

namespace afterhours {
namespace text_input {

inline float resolved_scale(const ui::UIComponent &cmp, const ui::Theme &theme) {
  return cmp.resolved_scaling_mode == ui::ScalingMode::Adaptive
             ? theme.ui_scale
             : 1.f;
}

// Size is divided by the scale adaptive layout will multiply it by.
inline void place_resolved(Entity &entity, RectangleType box, float scale) {
  auto &cmp = entity.get<ui::UIComponent>();
  const float s = scale > 0.f ? scale : 1.f;
  cmp.absolute = true;
  cmp.absolute_offset_is_size = false;
  cmp.absolute_pos_x = box.x;
  cmp.absolute_pos_y = box.y;
  cmp.desired[ui::Axis::X] = ui::pixels(box.width / s);
  cmp.desired[ui::Axis::Y] = ui::pixels(box.height / s);
}

// Text that no longer fills the field comes back to the start first.
inline float input_scroll_delta(float caret, float right, float content_w,
                                float scroll_x) {
  if (content_w <= 0.f)
    return 0.f;
  const float limit = content_w - 4.f;
  float delta = right < limit ? std::max(right - limit, -scroll_x) : 0.f;
  caret -= delta;
  if (caret > limit)
    delta += caret - limit;
  else if (caret < 4.f)
    delta += caret - 4.f;
  return std::max(delta, -scroll_x);
}

} // namespace text_input
} // namespace afterhours
