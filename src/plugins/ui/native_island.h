#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../../capture.h"
#include "../../rect.h"
#include "component_init.h"
#include "element_result.h"
#include "entity_management.h"
#include "imm_components.h"
#include "native_island_bridge.h"
#include "systems.h"

namespace afterhours::ui {

namespace native_islands {

// The app makes and owns Host::view; the library only borrows it.
struct Host {
  void *view = nullptr;
  std::string name;
};

struct Occluder {
  RectangleType rect{};
  std::string name;
  int layer = 0;
};

struct Resolved {
  std::string name;
  EntityID entity = -1;
  void *view = nullptr;
  RectangleType rect{};
  std::optional<RectangleType> clip;
  RectangleType visible_rect{};
  bool visible = false;
  std::vector<Occluder> occluders;
  int layer = 0;
  bool focused = false;

  bool covered() const { return !occluders.empty(); }
};

inline std::vector<Resolved> &snapshot() {
  static std::vector<Resolved> resolved;
  return resolved;
}
inline const std::vector<Resolved> &resolved() { return snapshot(); }
inline const Resolved *find(const std::string &name) {
  for (const Resolved &island : snapshot())
    if (island.name == name)
      return &island;
  return nullptr;
}

} // namespace native_islands

struct HasNativeIsland : BaseComponent {
  void *view = nullptr;
  std::string name;
  HasNativeIsland() = default;
  HasNativeIsland(void *v, std::string n) : view(v), name(std::move(n)) {}
};

namespace native_islands::detail {

inline const Entity *lookup(EntityID id) {
  if (id < 0)
    return nullptr;
  const OptEntity found = UICollectionHolder::getEntityForID(id);
  return found.valid() ? &found.asE() : nullptr;
}

inline bool hidden_chain(const Entity &entity) {
  for (const Entity *at = &entity; at && at->has<UIComponent>();
       at = lookup(at->get<UIComponent>().parent))
    if (at->get<UIComponent>().should_hide || at->has<ShouldHide>())
      return true;
  return false;
}

inline bool is_ancestor(EntityID maybe, const Entity &of) {
  if (!of.has<UIComponent>())
    return false;
  for (EntityID at = of.get<UIComponent>().parent; at >= 0;) {
    if (at == maybe)
      return true;
    const Entity *parent = lookup(at);
    if (!parent || !parent->has<UIComponent>())
      return false;
    at = parent->get<UIComponent>().parent;
  }
  return false;
}

inline bool empty(RectangleType r) { return r.width <= 0.f || r.height <= 0.f; }

inline RectangleType on_screen(const Entity &entity, RectangleType window) {
  RectangleType r = entity.get<UIComponent>().rect();
  const auto [has_clip, clip] =
      ui::detail::compute_intersected_clip_rect(entity);
  if (has_clip)
    r = rect::intersection(r, clip);
  return empty(window) ? r : rect::intersection(r, window);
}

// Transparent containers and label boxes are not occluders.
inline bool paints(const Entity &entity) {
  if (entity.has<HasImage>())
    return true;
  return entity.has<HasColor>() && entity.get<HasColor>().color().a > 0;
}

inline std::string name_of(const Entity &entity) {
  return entity.has<UIComponentDebug>()
             ? entity.get<UIComponentDebug>().name()
             : std::string{};
}

} // namespace native_islands::detail

namespace native_islands {

// Call after layout; occlusion follows the renderer's stable paint order.
template <typename InputAction>
inline const std::vector<Resolved> &publish(UIContext<InputAction> &ctx) {
  std::vector<Resolved> out;
  std::vector<RenderInfo> order = ctx.render_cmds;
  std::stable_sort(order.begin(), order.end(),
                   [](RenderInfo a, RenderInfo b) { return a.layer < b.layer; });
  const RectangleType window{0.f, 0.f, ctx.screen_width, ctx.screen_height};

  for (std::size_t i = 0; i < order.size(); i++) {
    const Entity *found = detail::lookup(order[i].id);
    if (!found)
      continue;
    const Entity &entity = *found;
    if (!entity.has<HasNativeIsland>() || !entity.has<UIComponent>())
      continue;
    if (std::any_of(out.begin(), out.end(), [&](const Resolved &r) {
          return r.entity == entity.id;
        }))
      continue;

    const HasNativeIsland &island = entity.get<HasNativeIsland>();
    Resolved r;
    r.name = island.name;
    r.entity = entity.id;
    r.view = island.view;
    r.rect = entity.get<UIComponent>().rect();
    r.layer = order[i].layer;
    r.focused = ctx.focus_id == entity.id;
    const auto [has_clip, clip] =
        ui::detail::compute_intersected_clip_rect(entity);
    if (has_clip)
      r.clip = clip;
    r.visible_rect = detail::on_screen(entity, window);
    r.visible = !detail::hidden_chain(entity) && !detail::empty(r.visible_rect);

    if (r.visible) {
      for (std::size_t j = i + 1; j < order.size(); j++) {
        const Entity *other = detail::lookup(order[j].id);
        if (!other)
          continue;
        const Entity &candidate = *other;
        if (!candidate.has<UIComponent>() || candidate.id == entity.id ||
            detail::hidden_chain(candidate) || !detail::paints(candidate))
          continue;
        if (detail::is_ancestor(candidate.id, entity) ||
            detail::is_ancestor(entity.id, candidate))
          continue;
        const RectangleType over = rect::intersection(
            detail::on_screen(candidate, window), r.visible_rect);
        if (!detail::empty(over))
          r.occluders.push_back(
              {over, detail::name_of(candidate), order[j].layer});
      }
    }
    {
      const capture::Scope scope(static_cast<int>(r.entity), r.layer);
      capture::record("native_island", r.visible_rect, colors::transparent(),
                      r.name.c_str());
    }
    out.push_back(std::move(r));
  }
  snapshot() = std::move(out);
  return snapshot();
}

// A null window is the backend's own; false where there's no adapter.
inline bool apply(void *native_window = nullptr) {
#if defined(AFTER_HOURS_SOKOL) && defined(__APPLE__)
  std::vector<AhIslandPlacement> placements;
  std::vector<std::vector<AhIslandRect>> occluders(snapshot().size());
  placements.reserve(snapshot().size());
  const auto bridge = [](RectangleType r) {
    return AhIslandRect{r.x, r.y, r.width, r.height};
  };
  for (std::size_t i = 0; i < snapshot().size(); i++) {
    const Resolved &r = snapshot()[i];
    for (const Occluder &o : r.occluders)
      occluders[i].push_back(bridge(o.rect));
    placements.push_back({r.view, r.name.c_str(), bridge(r.rect),
                          bridge(r.visible_rect),
                          occluders[i].empty() ? nullptr : occluders[i].data(),
                          static_cast<int>(occluders[i].size()), r.layer,
                          r.visible, r.focused});
  }
  return ah_islands_place(native_window,
                          placements.empty() ? nullptr : placements.data(),
                          static_cast<int>(placements.size()));
#else
  (void)native_window;
  return false;
#endif
}

inline void detach() {
  snapshot().clear();
#if defined(AFTER_HOURS_SOKOL) && defined(__APPLE__)
  ah_islands_detach_all();
#endif
}

} // namespace native_islands

template <typename InputAction>
struct PublishNativeIslands : System<UIContext<InputAction>> {
  void *native_window = nullptr;

  void for_each_with(Entity &, UIContext<InputAction> &ctx, float) override {
    native_islands::publish(ctx);
    native_islands::apply(native_window);
  }
};

namespace imm {

inline ElementResult native_view(HasUIContext auto &ctx, EntityParent ep_pair,
                                 ComponentConfig config,
                                 native_islands::Host host) {
  auto [entity, parent] = deref(ep_pair);
  if (host.name.empty())
    host.name = "native_island";
  if (config.debug_name.empty())
    config.with_debug_name(host.name);
  if (config.accessible.empty())
    config.with_accessible(AccessibleRole::Group, host.name);
  if (config.size.is_default)
    config.with_size(ComponentSize{expand(), expand()});
  init_component(ctx, ep_pair, config, ComponentType::Div, false, host.name);
  auto &island =
      entity.addComponentIfMissing<HasNativeIsland>(host.view, host.name);
  island.view = host.view;
  island.name = host.name;
  return {true, entity};
}

} // namespace imm
} // namespace afterhours::ui
