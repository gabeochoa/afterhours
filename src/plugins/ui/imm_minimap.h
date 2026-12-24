#pragma once

#include <algorithm>
#include <cmath>
#include <optional>

#include "imm_strip.h"

namespace afterhours {

namespace ui {

namespace imm {

/// What the minimap summarises, in content pixels on its axis: how much
/// content there is, where the viewport starts, and how much of it shows.
/// minimap_view() reads these off a HasScrollView for the common case, but
/// they are plain numbers because a document that scrolls itself -- a word
/// processor's own canvas, say -- has no HasScrollView to read.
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

/// Apply a minimap's answer to one axis, leaving the other where it was.
inline void apply_minimap_scroll(HasScrollView &scroll, Axis axis,
                                 float offset) {
  Vector2Type target = scroll.scroll_offset;
  if (axis == Axis::X)
    target.x = offset;
  else
    target.y = offset;
  scroll.scroll_to(target);
}

struct MinimapOptions {
  ColorType viewport_fill{255, 255, 255, 36};
  ColorType viewport_border{255, 255, 255, 170};
  float border_thickness = 1.f;
};

/// The viewport's rect on the map, empty when the view doesn't describe
/// anything. Content that fits shows the whole map as the viewport, because
/// that's what a reader is looking at.
inline RectangleType minimap_viewport_rect(RectangleType map, Axis axis,
                                           const MinimapView &view) {
  if (!view.valid() || map.width <= 0.f || map.height <= 0.f)
    return {};
  const bool vertical = axis != Axis::X;
  const float extent = vertical ? map.height : map.width;
  const float len = std::min(extent, extent * view.viewport / view.content);
  const float clamped = std::clamp(view.offset, 0.f, view.max_offset());
  const float along =
      view.max_offset() > 0.f
          ? (clamped / view.content) * extent
          : 0.f;
  const float start = std::clamp(along, 0.f, extent - len);
  if (vertical)
    return {map.x, map.y + start, map.width, len};
  return {map.x + start, map.y, len, map.height};
}

template <typename Payload> struct MinimapResult {
  StripResult<Payload> strip;
  /// Where the viewport should go, in content pixels, on the frame after a
  /// press or a scrub moved it. The caller applies it -- the minimap
  /// doesn't own the document, and a canvas that scrolls itself needs the
  /// number rather than a component poked behind its back.
  std::optional<float> scroll_to;
  bool scrubbing = false;

  EntityID id() const { return strip.id(); }
  Entity &ent() const { return strip.ent(); }
};

/// A minimap: the document at a glance, the viewport drawn on it, and the
/// pointer able to jump and scrub.
///
/// The items and the render callback are #680's strip, unchanged -- a line
/// of the document is a mark whose offset and extent are content pixels,
/// and the callback is the only place that knows a heading from a
/// paragraph. What this adds is the part every consumer was hand-rolling
/// around it: the viewport rectangle, and the bargain about what a press
/// means.
///
/// A press outside the viewport jumps, centring the viewport on the content
/// you pointed at. A press inside it grabs where you took hold, so dragging
/// the rectangle doesn't first jump it under the cursor. Either way the
/// drag scrubs continuously from there, clamped at both ends and still
/// clamped when you drag off the map, and gaps between marks are not dead
/// points because the press belongs to the rect.
///
/// ```cpp
/// auto map = minimap(ctx, mk(root, 1), Axis::Y, lines,
///     [](const StripDraw &d, const StripItem<Line> &line, size_t) {
///       draw_rectangle({d.rect.x + 6, d.rect.y, line.payload.width,
///                       std::max(1.5f, d.rect.height * 0.6f)},
///                      line.payload.color);
///     },
///     minimap_view(doc.get<HasScrollView>(), Axis::Y), {},
///     ComponentConfig{}.with_size({pixels(90), expand(1.f)}));
/// if (map.scroll_to)
///   apply_minimap_scroll(doc.get<HasScrollView>(), Axis::Y, *map.scroll_to);
/// ```
///
/// No keyboard, for the strip's reason: name the map with
/// with_accessible_name() and leave the keyboard path with the document it
/// summarises. An invalid view -- no content measured yet, most likely --
/// draws the items it was given, no viewport, and answers nothing, rather
/// than dividing by a content height that isn't there.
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
  // Last input pass's pointer, read before strip() replaces the items. The
  // strip state it returns carries the same numbers; reading them here is
  // what lets the scrub be decided against this frame's view.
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
      // Inside the viewport: keep hold of the spot grabbed. Outside: the
      // press asks to see that spot, so it lands in the middle.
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

  // The viewport paints after the marks and before whatever foreground the
  // caller stated, which strip() runs after its items for us.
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
