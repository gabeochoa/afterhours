#pragma once

#include <algorithm>
#include <cmath>
#include <optional>

#include "imm_strip.h"

namespace afterhours {
namespace ui {
namespace imm {

// Content pixels, so a self-scrolling canvas can use it too.
struct MinimapView {
  float content = 0.f;
  float offset = 0.f;
  float viewport = 0.f;

  [[nodiscard]] bool valid() const {
    return std::isfinite(content) && std::isfinite(offset) &&
           std::isfinite(viewport) && content > 0.f && viewport > 0.f;
  }
  [[nodiscard]] float max_offset() const {
    return valid() ? std::max(0.f, content - viewport) : 0.f;
  }
};

inline MinimapView minimap_view(const HasScrollView &scroll, Axis axis) {
  const bool vertical = axis != Axis::X;
  return {vertical ? scroll.content_size.y : scroll.content_size.x,
          vertical ? scroll.scroll_offset.y : scroll.scroll_offset.x,
          vertical ? scroll.viewport_or_zero().y
                   : scroll.viewport_or_zero().x};
}

inline void apply_minimap_scroll(HasScrollView &scroll, Axis axis,
                                 float offset) {
  Vector2Type target = scroll.scroll_offset;
  (axis == Axis::X ? target.x : target.y) = offset;
  scroll.scroll_to(target);
}

struct MinimapOptions {
  ColorType viewport_fill{255, 255, 255, 36};
  ColorType viewport_border{255, 255, 255, 170};
  float border_thickness = 1.f;
};

// Empty when invalid; content that fits is all viewport.
inline RectangleType minimap_viewport_rect(RectangleType map, Axis axis,
                                           const MinimapView &view) {
  if (!view.valid() || map.width <= 0.f || map.height <= 0.f)
    return {};
  const bool vertical = axis != Axis::X;
  const float extent = vertical ? map.height : map.width;
  const float len = std::min(extent, extent * view.viewport / view.content);
  const float clamped = std::clamp(view.offset, 0.f, view.max_offset());
  const float start =
      std::clamp(clamped / view.content * extent, 0.f, extent - len);
  if (vertical)
    return {map.x, map.y + start, map.width, len};
  return {map.x + start, map.y, len, map.height};
}

template <typename Payload> struct MinimapResult {
  StripResult<Payload> strip;
  std::optional<float> scroll_to; // the caller applies it
  bool scrubbing = false;

  EntityID id() const { return strip.id(); }
  Entity &ent() const { return strip.ent(); }
};

// Strip marks plus a viewport; outside presses centre, inside grab.
template <typename ItemsRange, typename Draw>
auto minimap(HasUIContext auto &ctx, EntityParent ep_pair, Axis axis,
             const ItemsRange &items, Draw &&draw, MinimapView view,
             MinimapOptions options = {},
             ComponentConfig config = ComponentConfig())
    -> MinimapResult<typename std::decay_t<
        typename std::decay_t<ItemsRange>::value_type>::payload_type> {
  auto [entity, parent] = deref(ep_pair);
  (void)parent;
  HasMinimap &state = entity.addComponentIfMissing<HasMinimap>();
  // Last input pass's pointer, before strip() replaces the items.
  const HasStrip *previous =
      entity.has<HasStrip>() ? &entity.get<HasStrip>() : nullptr;
  const std::optional<float> fraction =
      previous ? previous->pointer_fraction : std::nullopt;
  const bool pressed = previous && previous->pointer_pressed;
  const bool held = previous && previous->pointer_held;

  std::optional<float> scroll_to;
  if (view.valid() && fraction && (pressed || held)) {
    const float point = *fraction * view.content;
    if (pressed) {
      const float offset = std::clamp(view.offset, 0.f, view.max_offset());
      state.grab_offset = point >= offset && point <= offset + view.viewport
                              ? point - offset
                              : view.viewport * 0.5f;
      state.scrubbing = true;
    }
    if (state.scrubbing)
      scroll_to = std::clamp(point - state.grab_offset, 0.f,
                             view.max_offset());
  }
  if (!held)
    state.scrubbing = false;

  // Viewport after the marks, before the caller's foreground.
  const auto caller_fg = config.on_draw_fg;
  config.with_on_draw_fg(
      [axis, view, options, caller_fg](const RenderPrimitive::DrawContext &d) {
        const RectangleType viewport = minimap_viewport_rect(d.rect, axis, view);
        if (viewport.width > 0.f && viewport.height > 0.f) {
          draw_rectangle(viewport, options.viewport_fill);
          if (options.border_thickness > 0.f)
            draw_rectangle_outline(viewport, options.viewport_border,
                                   options.border_thickness);
        }
        if (caller_fg)
          caller_fg(d);
      });

  auto result = strip(ctx, ep_pair, axis, items, std::forward<Draw>(draw),
                      StripOptions{.total = view.valid() ? view.content : 0.f},
                      std::move(config));
  return {std::move(result), scroll_to, state.scrubbing};
}

} // namespace imm
} // namespace ui
} // namespace afterhours
