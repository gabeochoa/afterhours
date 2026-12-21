#pragma once

// A native view as a node in the tree: a web page, a video, a PDF, a
// terminal, a map -- anything the platform already renders well and an
// immediate-mode library should not reimplement.
//
// The split is the one the gap asked for. The platform half stays the
// app's: it makes the view, loads the page, owns its lifetime. The
// rectangle, the order and the focus are the library's to know, and
// they are what an app adding a subview by hand gets wrong -- a rect a
// frame stale on resize, a view above the whole canvas that no popover
// can get over, focus taken and not given back, and a pane invisible to
// capture, the harness and accessibility.
//
// So an island is a widget like any other, laid out, clipped, named and
// tabbed to, and after layout the library publishes what it resolved:
// the rect, the ancestor clip, what of it is actually on screen, what
// painted after it and covers part of it, its layer and whether it
// holds focus. A platform adapter places the views from that. On macOS
// a container view clips to the visible rect and a mask cuts the
// occluders out, so a popover over a web pane is a popover over a web
// pane rather than a web pane with a popover behind it.
//
// Opt in, because most games have no native views and should not scan
// for them every frame: include this, build islands, and either
// register PublishNativeIslands after layout or call
// native_islands::publish(ctx) and apply() where the frame is yours.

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

// What the app hands over. The view is borrowed: an NSView* on macOS,
// whatever another adapter says elsewhere. The library never creates,
// retains or destroys it, and an app that frees a view it is still
// building an island for has the same bug as one that frees a texture
// it is still drawing.
struct Host {
  void *view = nullptr;
  std::string name;
};

struct Occluder {
  RectangleType rect{};
  std::string name;
  int layer = 0;
};

// One island, after layout. This is also the harness's answer: a test
// that cannot photograph a WKWebView can still assert where it is, what
// clips it and what covers it.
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

inline bool hidden_chain(const Entity &entity) {
  const Entity *at = &entity;
  while (at) {
    if (!at->has<UIComponent>())
      return false;
    const UIComponent &cmp = at->get<UIComponent>();
    if (cmp.should_hide || at->has<ShouldHide>())
      return true;
    if (cmp.parent < 0)
      return false;
    const OptEntity parent = UICollectionHolder::getEntityForID(cmp.parent);
    if (!parent.valid())
      return false;
    at = &parent.asE();
  }
  return false;
}

inline bool is_ancestor(EntityID maybe, const Entity &of) {
  if (!of.has<UIComponent>())
    return false;
  EntityID at = of.get<UIComponent>().parent;
  while (at >= 0) {
    if (at == maybe)
      return true;
    const OptEntity parent = UICollectionHolder::getEntityForID(at);
    if (!parent.valid() || !parent.asE().has<UIComponent>())
      return false;
    at = parent.asE().get<UIComponent>().parent;
  }
  return false;
}

inline bool empty(RectangleType r) { return r.width <= 0.f || r.height <= 0.f; }

// A rect as it reaches the screen: its own clip, then the window.
inline RectangleType on_screen(const Entity &entity, RectangleType window) {
  RectangleType r = entity.get<UIComponent>().rect();
  const auto [has_clip, clip] =
      ui::detail::compute_intersected_clip_rect(entity);
  if (has_clip)
    r = rect::intersection(r, clip);
  return empty(window) ? r : rect::intersection(r, window);
}

// Whether this paints anything a native view would hide. A background
// with alpha, however translucent, and an image. A transparent container
// and a label's box are not occluders: the words in a popover arrive
// with the popover's background, and treating every label rect as solid
// would cut holes in a pane for text that is mostly air.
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

// Resolves every island built this frame against the layout that just
// ran, and remembers the answer for the harness, a capture and the
// adapter. Paint order is the renderer's own -- render_cmds stable
// sorted by layer, document order inside one -- so "what covers it" is
// what would have painted over it, not a guess from layers alone. A
// sibling later in the same layer covers an island exactly as a popover
// three layers up does.
template <typename InputAction>
inline const std::vector<Resolved> &publish(UIContext<InputAction> &ctx) {
  std::vector<Resolved> out;
  std::vector<RenderInfo> order = ctx.render_cmds;
  std::stable_sort(order.begin(), order.end(),
                   [](RenderInfo a, RenderInfo b) { return a.layer < b.layer; });
  const RectangleType window{0.f, 0.f, ctx.screen_width, ctx.screen_height};

  for (std::size_t i = 0; i < order.size(); i++) {
    const OptEntity found = UICollectionHolder::getEntityForID(order[i].id);
    if (!found.valid())
      continue;
    const Entity &entity = found.asE();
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
        const OptEntity other =
            UICollectionHolder::getEntityForID(order[j].id);
        if (!other.valid())
          continue;
        const Entity &candidate = other.asE();
        if (!candidate.has<UIComponent>() || candidate.id == entity.id ||
            detail::hidden_chain(candidate) || !detail::paints(candidate))
          continue;
        // An ancestor painted the ground the island sits on and a
        // descendant is the island's own; neither is in front of it.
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
      // In the capture, named and attributed, so a test reading draw
      // calls sees the pane the GPU never drew.
      const capture::Scope scope(static_cast<int>(r.entity), r.layer);
      capture::record("native_island", r.visible_rect, colors::transparent(),
                      r.name.c_str());
    }
    out.push_back(std::move(r));
  }
  snapshot() = std::move(out);
  return snapshot();
}

// Places the published islands with the platform. A null window is the
// backend's own; a test, or an app with a panel, names its own. False
// where there is no adapter or no window, and the snapshot is still the
// answer for an app placing views itself.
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

// After layout, before render. Register it where the post-layout systems
// go, or call publish() and apply() by hand in a frame that is already
// yours; this is those two calls with a system's name on them.
template <typename InputAction>
struct PublishNativeIslands : System<UIContext<InputAction>> {
  void *native_window = nullptr;
  bool place_views = true;

  void for_each_with(Entity &, UIContext<InputAction> &ctx, float) override {
    native_islands::publish(ctx);
    if (place_views)
      native_islands::apply(native_window);
  }
};

namespace imm {

// A native view in the tree. The config is the node's: size, layer,
// padding, whether it takes focus. The background is transparent unless
// the caller names one, because the canvas under a web pane is only
// seen while the page loads -- which is, in fairness, exactly when a
// caller may want a colour there.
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
