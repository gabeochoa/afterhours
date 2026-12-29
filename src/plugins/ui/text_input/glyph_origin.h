#pragma once

// Where a field's glyphs are, once, for everything that has to agree with
// them (hanabi #644).
//
// The renderer draws a label the resolved text inset inside its box, and
// autolayout starts every child, absolute ones included, at the parent's
// content origin. Neither text widget used both facts, and they dropped
// different ones: text_input placed its caret at the label's offset rather
// than the inset inside it, text_area added the padding layout had already
// applied and never added the inset. Measured off the draw calls the
// composer was dx=+0.00 dy=+4.90 at one window and dx=+3.00 dy=+6.90 at
// another, because its padding is a share of the window and the inset is
// not, and the search field was dx=-4.80, -5.20 once scrolled.
//
// Coordinates below are resolved pixels from the field's content origin --
// the point an absolute child is laid out from. Padding therefore does not
// appear in a text area's answer at all, and appears in a text input's only
// as the difference between its label offset and its computed padding.

#include <algorithm>

#include "../rendering.h"

namespace afterhours {
namespace text_input {

// What adaptive layout will multiply a pixels() value by. Proportional
// layout multiplies by nothing.
inline float resolved_scale(const ui::UIComponent &cmp, const ui::Theme &theme) {
  return cmp.resolved_scaling_mode == ui::ScalingMode::Adaptive
             ? theme.ui_scale
             : 1.f;
}

// One absolute child, placed in resolved pixels. The size goes back through
// pixels() divided by the scale adaptive layout will multiply it by -- the
// division text_area's line divs already did for their height, which was
// this bug noticed once -- and the position is stated as a position rather
// than a Size, so nothing multiplies it at all. At a ui scale of 2 the old
// spelling drew a composer's caret 176px right of its text, 38 low and
// twice as tall as its line.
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

// How far a single-line field's scroll has to move, decided against where
// the caret will actually be drawn and before the label's offset is
// written, so the glyphs and the caret move in the frame the keystroke
// landed. Text that no longer fills the field comes back to the start
// first: only scrolling far enough to put the caret on its margin left a
// short query that replaced a long one shifted left, half outside the
// field, until something else scrolled.
inline float input_scroll_delta(float caret, float right, float content_w,
                                float scroll_x, float margin = 4.f) {
  if (content_w <= 0.f)
    return 0.f;
  float delta = 0.f;
  if (right < content_w - margin)
    delta = std::max(right - (content_w - margin), -scroll_x);
  caret -= delta;
  if (caret > content_w - margin)
    delta += caret - (content_w - margin);
  else if (caret < margin)
    delta += caret - margin;
  return std::max(delta, -scroll_x);
}

} // namespace text_input
} // namespace afterhours
