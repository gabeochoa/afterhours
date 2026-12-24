#pragma once

#include <any>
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

template <typename Payload> struct StripItem {
  using payload_type = Payload;
  float offset = 0.f;
  float extent = 0.f;
  Payload payload{};
};

struct StripOptions {
  float total = 0.f; // caller units for the whole strip; 0 means pixels
};

struct StripDraw {
  RectangleType rect;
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
  std::optional<StripHit<Payload>> hovered;
  std::optional<StripHit<Payload>> pressed;
  std::optional<StripHit<Payload>> held;
  std::optional<StripHit<Payload>> clicked;

  operator bool() const { return clicked.has_value(); }
  EntityID id() const { return element.id(); }
  Entity &ent() const { return element.ent(); }
};

/// A strip of marks as one entity, hit-tested in its final on-screen frame.
/// Items are copied onto it; invalid ones keep their index and are skipped,
/// and items past the end draw but never hit. No keyboard or per-item
/// accessibility on purpose — name the strip, and give the thing it
/// summarises the keyboard path.
/// The range is a template so a vector deduces its payload; a span wouldn't.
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

  // Copy last pass's payloads before replacing the items, or a click renumbers.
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

  if (!config.draw_only && !config.ignore_pointer_events)
    config.with_hoverable();
  // Read the component at render time: hover resolves after layout, in this
  // frame, so a build-time capture would paint last frame's.
  config.with_on_draw_fg(
      [id = entity.id, caller_fg = config.on_draw_fg,
       draw = std::forward<Draw>(draw)](
          const RenderPrimitive::DrawContext &d) mutable {
        if (OptEntity opt = UICollectionHolder::getEntityForID(id);
            opt.valid() && opt.asE().template has<HasStrip>()) {
          const HasStrip &strip = opt.asE().template get<HasStrip>();
          if (const Items *current = std::any_cast<Items>(&strip.items))
            for (size_t i = 0; i < current->size(); ++i)
              if (strip.slot_drawable(i))
                draw(StripDraw{strip.item_rect(d.rect, i), d.scale,
                               strip.hovered == i, strip.held == i},
                     (*current)[i], i);
        }
        if (caller_fg)
          caller_fg(d);
      });
  ElementResult element = div(ctx, ep_pair, config);
  return {element, hovered, pressed, held, clicked};
}

} // namespace imm

} // namespace ui

} // namespace afterhours
