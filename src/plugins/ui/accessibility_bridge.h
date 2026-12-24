#pragma once

// Portable accessibility tree plus queued actions; see docs/plugins.md.

#include <cstdint>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../frame_loop.h"
#include "../../rect.h"
#include "accessibility_bridge_seam.h"
#include "systems.h"

namespace afterhours::ui::accessibility_bridge {

// Letterbox offset/scale from content_viewport (scale = 1/viewport.scale).
struct FrameTransform {
  float offset_x = 0.f;
  float offset_y = 0.f;
  float scale = 1.f;
};

// frame is the visible part only; identity packs the entity handle.
struct Element {
  std::uint64_t identity = 0;
  EntityID entity = -1;
  AccessibleRole role = AccessibleRole::None;
  std::string name;
  std::string value;
  std::string description;
  std::string identifier;
  RectangleType frame{};
  bool enabled = true;
  bool focused = false;
  bool pressable = false;
  bool adjustable = false;
  bool focusable = false;
  std::vector<Element> children;
};

enum struct Action { Press, Increment, Decrement, Focus };

inline std::vector<Element> &snapshot() {
  static std::vector<Element> tree;
  return tree;
}
inline const std::vector<Element> &tree() { return snapshot(); }

template <typename Pred>
inline const Element *find_in(const std::vector<Element> &elements,
                              Pred &&pred) {
  for (const Element &element : elements) {
    if (pred(element))
      return &element;
    if (const Element *found = find_in(element.children, pred))
      return found;
  }
  return nullptr;
}
inline const Element *find_by_identifier(std::string_view id) {
  return id.empty() ? nullptr
                    : find_in(tree(), [&](const Element &e) {
                        return e.identifier == id;
                      });
}
inline const Element *find_by_name(std::string_view name) {
  return name.empty() ? nullptr
                      : find_in(tree(), [&](const Element &e) {
                          return e.name == name;
                        });
}
inline std::size_t count_in(const std::vector<Element> &elements) {
  std::size_t total = elements.size();
  for (const Element &element : elements)
    total += count_in(element.children);
  return total;
}
inline std::size_t element_count() { return count_in(tree()); }

namespace detail {

inline std::uint64_t pack(EntityHandle handle) {
  return (static_cast<std::uint64_t>(handle.slot) << 32) | handle.gen;
}
inline EntityHandle unpack(std::uint64_t identity) {
  return {static_cast<EntityHandle::Slot>(identity >> 32),
          static_cast<EntityHandle::Generation>(identity)};
}

inline std::mutex &queue_mutex() {
  static std::mutex mutex;
  return mutex;
}
inline std::vector<std::pair<std::uint64_t, Action>> &queue() {
  static std::vector<std::pair<std::uint64_t, Action>> pending;
  return pending;
}

inline RectangleType screen_rect(const Entity &entity) {
  RectangleType rect = entity.get<UIComponent>().rect();
  if (entity.has<HasUIModifiers>())
    rect = entity.get<HasUIModifiers>().apply_modifier(rect);
  return ui::detail::apply_ancestor_transform(entity, rect);
}

inline bool empty(RectangleType r) { return r.width < 1.f || r.height < 1.f; }

inline RectangleType visible_rect(const Entity &entity,
                                  RectangleType screen) {
  RectangleType rect = screen_rect(entity);
  const auto [has_clip, clip] =
      ui::detail::compute_intersected_clip_rect(entity);
  if (has_clip)
    rect = rect::intersection(rect, clip);
  return empty(screen) ? rect : rect::intersection(rect, screen);
}

// Cluster parts only: dropdown options and tray segments are not parts.
inline void cluster_parts(const Entity &entity,
                          std::vector<EntityID> &out, int depth = 0) {
  if (depth > 64 || !entity.has<UIComponent>())
    return;
  for (EntityID child_id : entity.get<UIComponent>().children) {
    const OptEntity child = UICollectionHolder::getEntityForID(child_id);
    if (!child.valid())
      continue;
    if (!child.asE().has<InFocusCluster>())
      continue;
    out.push_back(child_id);
    cluster_parts(child.asE(), out, depth + 1);
  }
}

template <typename Wanted, typename Preferred>
inline EntityID cluster_part(const Entity &entity, Wanted wanted,
                             Preferred preferred) {
  std::vector<EntityID> parts;
  cluster_parts(entity, parts);
  EntityID fallback = -1;
  for (EntityID part_id : parts) {
    const OptEntity part = UICollectionHolder::getEntityForID(part_id);
    if (!part.valid() || !wanted(part.asE()))
      continue;
    if (preferred(part.asE()))
      return part_id;
    if (fallback < 0)
      fallback = part_id;
  }
  return fallback;
}

template <typename Wanted> inline EntityID part_with(const Entity &entity) {
  return cluster_part(
      entity, [](const Entity &p) { return p.has<Wanted>(); },
      [](const Entity &p) { return !p.has<SkipWhenTabbing>(); });
}

inline bool takes_input(const Entity &entity) {
  return entity.has_any<HasClickListener, HasDragListener,
                        HasLeftRightListener>() &&
         !entity.has<DoesNotTakeFocus>() && !entity.hasTag(UITag::DrawOnly);
}

// No press for text fields (caret needs a pointer) or trays (segments press).
inline EntityID press_target(const Entity &entity, AccessibleRole role) {
  if (role == AccessibleRole::TextInput || entity.has<HasTray>())
    return -1;
  if (entity.has<HasClickListener>() && !entity.hasTag(UITag::DrawOnly))
    return entity.id;
  return part_with<HasClickListener>(entity);
}

inline EntityID adjust_target(const Entity &entity) {
  if (entity.has<HasLeftRightListener>())
    return entity.id;
  return part_with<HasLeftRightListener>(entity);
}

inline EntityID focus_target(const Entity &entity) {
  if (entity.has<FocusProxy>() || takes_input(entity))
    return entity.id;
  return cluster_part(entity, takes_input, [](const Entity &p) {
    return !p.has<SkipWhenTabbing>() && !p.get<UIComponent>().skip_when_tabbing;
  });
}

inline bool reachable(const Entity &entity) {
  return entity.has<UIComponent>() &&
         entity.get<UIComponent>().was_rendered_to_screen &&
         !entity.get<UIComponent>().should_hide && !entity.has<ShouldHide>() &&
         !ui::detail::in_inert_subtree(entity);
}

} // namespace detail

// Queue for the next publish; false if unknown, disabled, or not offered.
inline bool perform(std::uint64_t identity, Action action) {
  const Element *element = find_in(
      tree(), [&](const Element &e) { return e.identity == identity; });
  if (!element || !element->enabled)
    return false;
  const bool offered = action == Action::Press      ? element->pressable
                       : action == Action::Focus    ? element->focusable
                                                    : element->adjustable;
  if (!offered)
    return false;
  {
    std::lock_guard<std::mutex> lock(detail::queue_mutex());
    if (detail::queue().size() >= 64)
      return false;
    detail::queue().emplace_back(identity, action);
  }
  frame_loop::request_frame(); // wake an on-demand loop
  return true;
}

namespace detail {

inline bool queue_from_platform(std::uint64_t identity, int action) {
  return action >= AH_AT_PRESS && action <= AH_AT_FOCUS &&
         perform(identity, static_cast<Action>(action)); // same order
}

// A segment is not a tab stop: select it, then focus its tray.
inline bool focus_through_tray(Entity &entity, EntityID &tray_id) {
  EntityID parent_id =
      entity.has<UIComponent>() ? entity.get<UIComponent>().parent : -1;
  for (int depth = 0; depth < 64 && parent_id >= 0; depth++) {
    OptEntity parent = UICollectionHolder::getEntityForID(parent_id);
    if (!parent.valid() || !parent.asE().has<UIComponent>())
      return false;
    Entity &candidate = parent.asE();
    if (candidate.has<HasTray>()) {
      HasTray &tray = candidate.get<HasTray>();
      const auto &navigable = tray.navigable_children;
      const auto at = std::find(navigable.begin(), navigable.end(), entity.id);
      if (at != navigable.end()) {
        tray.selection_index = static_cast<int>(at - navigable.begin());
        tray_id = candidate.id;
        return true;
      }
      int index = 0;
      for (EntityID child_id : candidate.get<UIComponent>().children) {
        const OptEntity child = UICollectionHolder::getEntityForID(child_id);
        if (!child.valid() || !child.asE().has<HasClickListener>())
          continue;
        if (child_id == entity.id) {
          tray.selection_index = index;
          tray_id = candidate.id;
          return true;
        }
        index++;
      }
      return false;
    }
    parent_id = candidate.get<UIComponent>().parent;
  }
  return false;
}

template <typename InputAction>
inline void move_focus(UIContext<InputAction> &ctx, Entity &entity,
                       EntityID target) {
  EntityID tray_id = -1;
  if (focus_through_tray(entity, tray_id))
    ctx.set_focus(tray_id, FocusSource::Explicit);
  else if (target >= 0)
    ctx.set_focus(target, FocusSource::Explicit);
}

template <typename InputAction>
inline void drain(UIContext<InputAction> &ctx) {
  std::vector<std::pair<std::uint64_t, Action>> pending;
  {
    std::lock_guard<std::mutex> lock(queue_mutex());
    pending = std::move(queue());
    queue().clear();
  }
  for (const auto &[identity, action] : pending) {
    // By handle, guards re-checked: the tree may be a frame old.
    OptEntity found = UICollectionHolder::resolve(unpack(identity));
    if (!found.valid())
      continue;
    Entity &entity = found.asE();
    if (!reachable(entity) || is_disabled(entity) ||
        !ctx.is_input_allowed(entity.id))
      continue;
    const AccessibleRole role = entity.has<HasAccessibility>()
                                    ? entity.get<HasAccessibility>().role
                                    : AccessibleRole::None;

    if (action == Action::Focus) {
      move_focus(ctx, entity, focus_target(entity));
      continue;
    }
    if (action == Action::Increment || action == Action::Decrement) {
      const EntityID target = adjust_target(entity);
      OptEntity listener = UICollectionHolder::getEntityForID(target);
      if (listener.valid() && !is_disabled(listener.asE()))
        listener.asE().get<HasLeftRightListener>().cb(
            listener.asE(), action == Action::Increment ? 1 : -1);
      continue;
    }
    const EntityID target = press_target(entity, role);
    OptEntity clickable = UICollectionHolder::getEntityForID(target);
    if (!clickable.valid() || is_disabled(clickable.asE()))
      continue;
    if (const EntityID focus = focus_target(entity); focus >= 0)
      move_focus(ctx, entity, focus);
    HasClickListener &listener = clickable.asE().get<HasClickListener>();
    if (listener.cb)
      listener.cb(clickable.asE());
    listener.down = true;
  }
}

template <typename InputAction> struct Builder {
  UIContext<InputAction> &ctx;
  RectangleType screen;
  FrameTransform transform;
  std::set<EntityID> emitted;
  std::set<EntityID> visited;

  void visit(const Entity &entity, bool suppress_text,
             std::vector<Element> &out, int depth = 0) {
    if (depth > 64 || !entity.has<UIComponent>() ||
        !visited.insert(entity.id).second)
      return;
    const UIComponent &cmp = entity.get<UIComponent>();
    // A gate drops the element, not its subtree: modals sit inside gated roots.
    if (!cmp.was_rendered_to_screen || cmp.should_hide ||
        entity.has<ShouldHide>() || entity.has<Inert>())
      return;

    const HasAccessibility *semantics =
        entity.has<HasAccessibility>() ? &entity.get<HasAccessibility>()
                                       : nullptr;
    AccessibleRole role = semantics ? semantics->role : AccessibleRole::None;
    const std::string name = semantics ? semantics->name : std::string{};
    bool emit = semantics && !entity.has<InFocusCluster>() &&
                ctx.is_input_allowed(entity.id);
    if (emit && role == AccessibleRole::None) {
      role = AccessibleRole::Text;
      emit = !suppress_text && !accessible_is_blank(name);
    }
    if (emit && role == AccessibleRole::Group &&
        accessible_is_blank(name) &&
        accessible_is_blank(semantics->description))
      emit = false; // unnamed group is layout
    if (emit && role == AccessibleRole::Image && accessible_is_blank(name))
      emit = false; // unnamed image is decoration

    const RectangleType frame = emit ? visible_rect(entity, screen)
                                     : RectangleType{};
    if (emit && empty(frame))
      emit = false;

    const auto children = [&](bool suppress, std::vector<Element> &into) {
      for (EntityID child_id : cmp.children) {
        const OptEntity child = UICollectionHolder::getEntityForID(child_id);
        if (child.valid())
          visit(child.asE(), suppress, into, depth + 1);
      }
    };

    if (!emit) {
      children(suppress_text, out);
      return;
    }

    Element element;
    element.identity = pack(UICollectionHolder::handle_for(entity));
    element.entity = entity.id;
    element.role = role;
    element.name = name;
    element.value = semantics->value;
    element.description = semantics->description;
    if (entity.has<UIComponentDebug>() &&
        entity.get<UIComponentDebug>().type == UIComponentDebug::Type::custom)
      element.identifier = entity.get<UIComponentDebug>().name_value;
    element.frame = {transform.offset_x + frame.x * transform.scale,
                     transform.offset_y + frame.y * transform.scale,
                     frame.width * transform.scale,
                     frame.height * transform.scale};
    element.enabled = !is_disabled(entity);
    element.pressable = element.enabled && press_target(entity, role) >= 0;
    element.adjustable = element.enabled && adjust_target(entity) >= 0;
    element.focusable = element.enabled && focus_target(entity) >= 0;
    emitted.insert(entity.id);

    const bool holds_text = role == AccessibleRole::Group ||
                            role == AccessibleRole::Tab;
    children(!holds_text, element.children);
    out.push_back(std::move(element));
  }

  // Tray selection first, then the nearest emitted ancestor.
  EntityID focused_element() const {
    EntityID at = ctx.focus_id;
    if (at < 0)
      return -1;
    if (const OptEntity focused = UICollectionHolder::getEntityForID(at);
        focused.valid() && focused.asE().has<HasTray>()) {
      const HasTray &tray = focused.asE().get<HasTray>();
      if (!tray.navigable_children.empty()) {
        const int index =
            std::clamp(tray.selection_index, 0,
                       static_cast<int>(tray.navigable_children.size()) - 1);
        at = tray.navigable_children[static_cast<std::size_t>(index)];
      }
    }
    for (int depth = 0; depth < 64 && at >= 0; depth++) {
      if (emitted.contains(at))
        return at;
      const OptEntity entity = UICollectionHolder::getEntityForID(at);
      if (!entity.valid() || !entity.asE().has<UIComponent>())
        return -1;
      at = entity.asE().get<UIComponent>().parent;
    }
    return -1;
  }

  void mark_focus(std::vector<Element> &elements, EntityID focused) {
    for (Element &element : elements) {
      element.focused = element.entity == focused;
      mark_focus(element.children, focused);
    }
  }
};

inline int seam_role(AccessibleRole role) {
  // Indexed by AccessibleRole; None and Text both read as text.
  static constexpr int roles[] = {
      AH_AT_TEXT,    AH_AT_BUTTON, AH_AT_CHECKBOX, AH_AT_RADIO,
      AH_AT_SLIDER,  AH_AT_SWITCH, AH_AT_STEPPER,  AH_AT_DROPDOWN,
      AH_AT_TEXT_INPUT, AH_AT_TEXT, AH_AT_GROUP,  AH_AT_IMAGE,
      AH_AT_PROGRESS, AH_AT_TAB_GROUP, AH_AT_LINK};
  const auto i = static_cast<std::size_t>(role);
  return i < std::size(roles) ? roles[i] : AH_AT_TEXT;
}
inline void flatten(const std::vector<Element> &elements,
                    std::uint64_t parent, std::vector<AhAtElement> &out) {
  for (const Element &element : elements) {
    out.push_back({element.identity,
                   parent,
                   seam_role(element.role),
                   element.name.c_str(),
                   element.value.c_str(),
                   element.description.c_str(),
                   element.identifier.c_str(),
                   element.frame.x,
                   element.frame.y,
                   element.frame.width,
                   element.frame.height,
                   element.enabled,
                   element.focused,
                   element.pressable,
                   element.adjustable,
                   element.focusable});
    flatten(element.children, element.identity, out);
  }
}

inline AhAtSyncStats &stats() {
  static AhAtSyncStats last;
  return last;
}

inline bool sync(void *target, int target_kind) {
#if defined(AFTER_HOURS_AT_MACOS)
  std::vector<AhAtElement> flat;
  flat.reserve(element_count());
  flatten(tree(), 0, flat);
  AhAtSyncStats fresh;
  const bool synced =
      ah_at_sync(target, target_kind, flat.empty() ? nullptr : flat.data(),
                 static_cast<int>(flat.size()), &detail::queue_from_platform,
                 &fresh);
  if (synced)
    stats() = fresh;
  return synced;
#else
  (void)target;
  (void)target_kind;
  return false;
#endif
}

} // namespace detail

// After post-layout and HandleClicks, or a replayed press gets cleared.
template <typename InputAction>
inline const std::vector<Element> &
publish(UIContext<InputAction> &ctx, FrameTransform transform = {}) {
  detail::drain(ctx);
  detail::Builder<InputAction> builder{
      ctx, {0.f, 0.f, ctx.screen_width, ctx.screen_height}, transform, {}, {}};
  std::vector<Element> out;
  for (const auto &entity :
       UICollectionHolder::get().collection.get_entities()) {
    if (entity && entity->has<UIComponent>() &&
        entity->get<UIComponent>().parent == -1)
      builder.visit(*entity, false, out);
  }
  builder.mark_focus(out, builder.focused_element());
  snapshot() = std::move(out);
  return snapshot();
}

// Null means sokol's window; raylib passes GetWindowHandle().
inline bool apply(void *native_window = nullptr) {
  return detail::sync(native_window, AH_AT_WINDOW);
}
inline bool apply_to_view(void *native_view) {
  return native_view && detail::sync(native_view, AH_AT_VIEW);
}

inline const AhAtSyncStats &last_sync() { return detail::stats(); }

inline void detach() {
  snapshot().clear();
  {
    std::lock_guard<std::mutex> lock(detail::queue_mutex());
    detail::queue().clear();
  }
  detail::stats() = {};
#if defined(AFTER_HOURS_AT_MACOS)
  ah_at_detach();
#endif
}

} // namespace afterhours::ui::accessibility_bridge

namespace afterhours::ui {

// Register after ui::setup() so publish runs after post-layout.
template <typename InputAction>
struct PublishAccessibilityBridge : System<UIContext<InputAction>> {
  void *native_window = nullptr;
  accessibility_bridge::FrameTransform frame_transform;

  void for_each_with(Entity &, UIContext<InputAction> &ctx, float) override {
    accessibility_bridge::publish(ctx, frame_transform);
    accessibility_bridge::apply(native_window);
  }
};

} // namespace afterhours::ui
