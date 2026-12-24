#pragma once

// The plain renderer for notifications::Queue: raw rectangles and the default
// font, no UI context, layout or theme. A designed panel like toss's codec
// box will still draw its own — this is for games that want notices on screen
// today, and it's what proves the queue doesn't need the UI plugin.

#include "../drawing_helpers.h"
#include "notifications.h"

#include <algorithm>

namespace afterhours::notifications {

struct DrawStyle {
  Color panel{22, 30, 40, 255};
  Color ink{230, 240, 245, 255};
  Color dim{150, 170, 185, 255};
  Color accent{60, 170, 220, 255};
  Color urgent{240, 80, 60, 255};
  // Priority at or above this gets the urgent stripe. It's a style choice, so
  // the queue itself never has to know what counts as urgent.
  int urgent_priority = 5;
  float font_size = 18.0f;
  float padding = 12.0f;
  float gap = 8.0f;
};

inline float item_height(const Item &item, const DrawStyle &style) {
  float h = 2.0f * style.padding + 6.0f; // expiry bar, or its empty space
  if (!item.sender().empty()) h += style.font_size + 6.0f;
  h += static_cast<float>(item.lines().size()) * (style.font_size + 4.0f);
  return h;
}

// Draws the visible items downward from rect's top-left, at rect's width.
// Height isn't a clip; the height used comes back so a caller can tell
// whether it fit and lower max_visible if it didn't.
inline float draw_queue(const Queue &queue, RectangleType rect,
                        const DrawStyle &style = {}) {
  float y = rect.y;
  for (const Item *item : queue.visible()) {
    const float h = item_height(*item, style);
    draw_rectangle(RectangleType{rect.x, y, rect.width, h}, style.panel);
    draw_rectangle(
        RectangleType{rect.x, y, 6.0f, h},
        item->priority() >= style.urgent_priority ? style.urgent : style.accent);
    float text_y = y + style.padding;
    const float text_x = rect.x + 6.0f + style.padding;
    if (!item->sender().empty()) {
      draw_text(item->sender().c_str(), text_x, text_y, style.font_size,
                style.ink);
      text_y += style.font_size + 6.0f;
    }
    for (const std::string &line : item->lines()) {
      draw_text(line.c_str(), text_x, text_y, style.font_size, style.dim);
      text_y += style.font_size + 4.0f;
    }
    if (!item->permanent()) {
      const float bar_w = std::max(0.0f, rect.width - 6.0f);
      draw_rectangle(RectangleType{rect.x + 6.0f, y + h - 4.0f,
                                   bar_w * (1.0f - item->progress()), 4.0f},
                     style.accent);
    }
    y += h + style.gap;
  }
  return y > rect.y ? y - style.gap - rect.y : 0.0f;
}

} // namespace afterhours::notifications
