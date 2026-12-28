#pragma once

#include <any>
#include <functional>
#include <optional>
#include <type_traits>
#include <span>
#include <utility>
#include <vector>

#include "components.h"
#include "element_result.h"
#include "imm_primitives.h"

namespace afterhours {

namespace ui {

namespace imm {

/// One mark in a strip: where it starts, how much of the strip it owns, and
/// whatever the caller wants back when it is hovered or clicked.
template <typename Payload> struct StripItem {
  using payload_type = Payload;
  float offset = 0.f;
  float extent = 0.f;
  Payload payload{};
};

struct StripOptions {
  /// The caller's units for the whole strip: content pixels for a minimap,
  /// seconds for a timeline, samples for a sparkline. 0 means offsets are
  /// already rect() pixels. The scaling happens against the final rect,
  /// so a strip that expands to whatever layout gives it still lands its
  /// marks where they belong.
  float total = 0.f;
};

/// What a draw callback is handed for one item.
struct StripDraw {
  /// The item's slice of the strip, on screen: its extent along the axis,
  /// the whole strip across it.
  RectangleType rect;
  /// The resolved ui_scale for an Adaptive widget, 1 otherwise, as in
  /// RenderPrimitive::DrawContext.
  float scale = 1.f;
  bool hovered = false;
  bool held = false;
};

template <typename Payload> struct StripHit {
  size_t index = 0;
  Payload payload{};
};

template <typename Payload> struct StripResult {
  ElementResult element;
  /// As of the last input pass, against the items as they were then: the
  /// payloads are copies taken before this build replaced the items, so a
  /// thread that grew between the click and the build cannot renumber it.
  std::optional<StripHit<Payload>> hovered;
  /// The press edge. A minimap jumps on this rather than waiting for the
  /// release.
  std::optional<StripHit<Payload>> pressed;
  /// Where the held press started, for as long as it is held.
  std::optional<StripHit<Payload>> held;
  /// Released on the item the press started on.
  std::optional<StripHit<Payload>> clicked;
  /// The pointer 0..1 along the strip, clamped, with its press edge and
  /// held state against the rect rather than an item -- what a minimap
  /// scrubs with.
  std::optional<float> pointer_fraction;
  bool pointer_pressed = false;
  bool pointer_held = false;

  operator bool() const { return clicked.has_value(); }
  EntityID id() const { return element.id(); }
  Entity &ent() const { return element.ent(); }
};

/// A strip of marks as one entity (hanabi #327): a minimap, a scrollbar's
/// worth of ticks, a sparkline, a timeline, a tab underline.
///
/// with_draw_only() made a decorative mark cheaper and left it an entity;
/// hanabi measured 2,263 of them at 1.33ms of an 8.14ms frame, to draw dots
/// carrying a rect and a colour each. Here the items are a vector on one
/// entity, drawn in one custom-draw pass and hit-tested by the library
/// against the same offsets, in the strip's final on-screen frame -- inside
/// a scroll view or under a rotated ancestor included, which is the
/// coordinate work a hand-rolled on_draw_fg has to redo and get wrong.
///
/// ```cpp
/// std::vector<StripItem<int>> marks; // offset/extent in content pixels
/// auto rail = strip(ctx, mk(root, 0), Axis::Y, marks,
///     [](const StripDraw &d, const StripItem<int> &mark, size_t) {
///       draw_rectangle({d.rect.x + 4, d.rect.y, d.rect.width - 8,
///                       std::max(2.f, d.rect.height)}, colour_of(mark));
///     },
///     StripOptions{.total = content_height},
///     ComponentConfig{}.with_size({pixels(24), expand(1.f)}));
/// if (rail.pressed) jump_to(rail.pressed->payload);
/// ```
///
/// Items are copied onto the entity (capacity retained across frames), so a
/// vector built for the call may die at the end of it. The last item drawn
/// wins an overlap, a gap between items is nothing rather than the nearest
/// mark -- make the extents contiguous for a rail with no dead points --
/// and an item with no extent or a non-finite offset is skipped by draw and
/// hit test alike, keeping its index. Items past the end of the strip are
/// drawn where they are unless the config clips (with_overflow(Hidden));
/// they are never hit, because the pointer is not on the strip there. A
/// config on_draw_fg still runs, after the items.
///
/// No keyboard and no per-item accessibility, deliberately: 2,263 tab stops
/// is not an interface, and the strip is one hoverable entity that takes no
/// focus. Name the strip itself with with_accessible_name() and give the
/// thing it summarises the keyboard path, as a minimap's transcript already
/// has. with_draw_only() or with_ignore_pointer_events() makes it purely
/// decorative. Dragging it is a drag listener's job, not this primitive's.
// Items is a vector, span or array of StripItem<Payload> -- a span
// parameter alone would not deduce the payload from the vector every
// caller actually has.
template <typename ItemsRange, typename Draw>
auto strip(HasUIContext auto &ctx, EntityParent ep_pair, Axis axis,
           const ItemsRange &items_range, Draw &&draw,
           StripOptions options = {},
           ComponentConfig config = ComponentConfig())
    -> StripResult<typename std::decay_t<
        typename std::decay_t<ItemsRange>::value_type>::payload_type> {
  using Item = std::decay_t<typename std::decay_t<ItemsRange>::value_type>;
  using Payload = typename Item::payload_type;
  const std::span<const Item> items(items_range);
  auto [entity, parent] = deref(ep_pair);
  (void)parent;
  HasStrip &state = entity.addComponentIfMissing<HasStrip>();

  // Last pass's answers, against last pass's items, before they are replaced.
  using Items = std::vector<StripItem<Payload>>;
  const Items *previous = std::any_cast<Items>(&state.items);
  const auto hit = [&](std::optional<size_t> index)
      -> std::optional<StripHit<Payload>> {
    if (!index || !previous || *index >= previous->size())
      return std::nullopt;
    return StripHit<Payload>{*index, (*previous)[*index].payload};
  };
  std::optional<StripHit<Payload>> hovered = hit(state.hovered);
  std::optional<StripHit<Payload>> pressed = hit(state.pressed);
  std::optional<StripHit<Payload>> held = hit(state.held);
  std::optional<StripHit<Payload>> clicked = hit(state.clicked);

  state.axis = axis == Axis::X ? Axis::X : Axis::Y;
  state.total = options.total;
  state.slots.resize(items.size());
  for (size_t i = 0; i < items.size(); ++i)
    state.slots[i] = {items[i].offset, items[i].extent};
  if (Items *retained = std::any_cast<Items>(&state.items))
    retained->assign(items.begin(), items.end());
  else
    state.items = Items(items.begin(), items.end());

  // The draw reads the component at render time rather than capturing the
  // items: hovered and held are resolved after layout, in this same frame,
  // and a capture taken at build would paint last frame's hover.
  const EntityID id = entity.id;
  state.draw_items = [id, draw = std::forward<Draw>(draw)](
                         RectangleType rect, float scale) mutable {
    OptEntity opt = UICollectionHolder::getEntityForID(id);
    if (!opt.valid() || !opt.asE().template has<HasStrip>())
      return;
    const HasStrip &strip = opt.asE().template get<HasStrip>();
    const Items *current = std::any_cast<Items>(&strip.items);
    if (!current)
      return;
    for (size_t i = 0; i < current->size(); ++i) {
      if (!strip.slot_drawable(i))
        continue;
      draw(StripDraw{strip.item_rect(rect, i), scale, strip.hovered == i,
                     strip.held == i},
           (*current)[i], i);
    }
  };

  if (!config.draw_only && !config.ignore_pointer_events)
    config.with_hoverable();
  const auto caller_fg = config.on_draw_fg;
  config.with_on_draw_fg(
      [id, caller_fg](const RenderPrimitive::DrawContext &d) {
        if (OptEntity opt = UICollectionHolder::getEntityForID(id);
            opt.valid() && opt.asE().template has<HasStrip>()) {
          const HasStrip &strip = opt.asE().template get<HasStrip>();
          if (strip.draw_items)
            strip.draw_items(d.rect, d.scale);
        }
        if (caller_fg)
          caller_fg(d);
      });

  ElementResult element = div(ctx, ep_pair, config);
  return {element, hovered, pressed, held, clicked, state.pointer_fraction,
          state.pointer_pressed, state.pointer_held};
}

} // namespace imm

} // namespace ui

} // namespace afterhours
