#pragma once

// The semantics, said out loud: a tree of elements an assistive technology
// can read, built from the HasAccessibility every widget already stamps,
// plus the actions that make reading it worth anything.
//
// accessibility.h gave widgets names, roles and values, and until now the
// only reader was a test script. A canvas still looks like one empty
// rectangle to VoiceOver. This header is the half that knows nothing
// about a platform: after layout it resolves the drawn tree into elements
// with a role, a name, a value, the part of the frame that's actually on
// screen, and whether each one can be pressed, adjusted or focused. An
// adapter puts that in front of a platform -- macOS first, in
// accessibility_bridge_macos.h -- and UIA or AT-SPI would read the same
// tree rather than re-deriving it from entities.
//
// Two things about this library make the resolving less obvious than a
// tree walk sounds, and they're most of what's below.
//
// A widget is several entities. A checkbox carries its semantics on the
// row, its click on the indicator, and its name again on a label child;
// exposing all three reads as "Mute, checkbox, Mute, button". The library
// already knows which entities are parts, because focus needed to know:
// InFocusCluster marks them, and segmented control and rating deliberately
// remove it from their segments and stars so those stay separate controls.
// The bridge reads that same marker, drops plain text inside a widget (a
// progress bar's own "Loading: 75%" label, an alert's title), and keeps
// the real controls a widget contains -- an open dropdown's options, an
// alert's dismiss button. Actions then go the other way, from the row
// VoiceOver pressed to the indicator that owns the click.
//
// A press is not a callback call. Widgets read a listener's `down` flag
// on the next build, and HandleClicks clears that flag before it fires
// anything, so an action replayed at event time can be erased before any
// widget sees it, and one replayed for a tray would never reach the
// navigation system that forwards it. Actions queue here and drain at the
// start of publish(), which runs after the post-layout systems, so `down`
// survives into the build that reads it exactly as a keyboard press does.
//
// Opt in, because walking the tree every frame is work a game with no
// desktop window shouldn't do: include this, then register
// PublishAccessibilityBridge after ui::setup(), or call publish(ctx) and
// apply() where the frame is yours. Publishing works everywhere and is
// how a test asserts what a screen reader would get; apply() is false
// where no adapter is compiled in.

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

// Layout points to window points, for an app that presents a fixed
// resolution into a differently shaped window. Identity for an app that
// lays out at the window's own size, which is most of them. A letterboxed
// app takes these from window_manager::content_viewport: the offset is
// dest.x/dest.y and the scale is 1 / viewport.scale.
struct FrameTransform {
  float offset_x = 0.f;
  float offset_y = 0.f;
  float scale = 1.f;
};

// One element, after layout. `frame` is the visible part: the rect layout
// gave the widget, through its ancestors' transforms and scroll, cut by
// the same intersected clip the scissor and hit-testing read, then by the
// screen. A widget scrolled clean out of its viewport isn't here at all.
struct Element {
  std::uint64_t identity = 0; // packed EntityHandle; see the seam
  EntityHandle handle = EntityHandle::invalid();
  EntityID entity = -1;
  AccessibleRole role = AccessibleRole::None;
  std::string name;
  std::string value;
  std::string description;
  std::string identifier; // the custom debug name, when there is one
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

inline const Element *find_in(const std::vector<Element> &elements,
                              std::string_view wanted, bool by_identifier) {
  for (const Element &element : elements) {
    if ((by_identifier ? element.identifier : element.name) == wanted)
      return &element;
    if (const Element *found =
            find_in(element.children, wanted, by_identifier))
      return found;
  }
  return nullptr;
}
inline const Element *find_by_identifier(std::string_view identifier) {
  return identifier.empty() ? nullptr : find_in(tree(), identifier, true);
}
inline const Element *find_by_name(std::string_view name) {
  return name.empty() ? nullptr : find_in(tree(), name, false);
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

inline const Element *find_identity(const std::vector<Element> &elements,
                                    std::uint64_t identity) {
  for (const Element &element : elements) {
    if (element.identity == identity)
      return &element;
    if (const Element *found = find_identity(element.children, identity))
      return found;
  }
  return nullptr;
}

// The box the widget actually occupies on screen, matrix included. An
// accessibility frame is axis-aligned, so a turned or tilted widget
// reports the box round it rather than a rect nobody painted.
inline RectangleType screen_rect(const Entity &entity) {
  return ui::detail::on_screen_bounds(entity, entity.get<UIComponent>().rect());
}

inline bool empty(RectangleType r) { return r.width < 1.f || r.height < 1.f; }

inline RectangleType visible_rect(const Entity &entity,
                                  RectangleType screen) {
  RectangleType rect = screen_rect(entity);
  const auto [has_clip, clip] =
      ui::detail::compute_intersected_clip_rect(entity);
  if (has_clip)
    rect = rect::intersection(
        rect, ui::detail::entity_space_to_screen(entity, clip));
  for (const ClipMask &mask : ui::detail::clip_masks(entity))
    rect = rect::intersection(rect, ui::detail::on_screen_bounds(entity, mask.rect));
  return empty(screen) ? rect : rect::intersection(rect, screen);
}

// The parts a widget is made of, in tree order. Only cluster members
// count: a dropdown's trigger is a part and its open options aren't, so a
// press on the dropdown opens it instead of picking whatever the walk
// found first.
inline void cluster_parts(const Entity &entity,
                          std::vector<EntityID> &out, int depth = 0) {
  if (depth > 64 || !entity.has<UIComponent>())
    return;
  for (EntityID child_id : entity.get<UIComponent>().children) {
    const OptEntity child = UICollectionHolder::getEntityForID(child_id);
    if (!child.valid())
      continue;
    // Only through cluster members. A group's descendants include every
    // widget inside it, and a press that walked the whole subtree would
    // hand the group whichever checkbox came first.
    if (!child.asE().has<InFocusCluster>())
      continue;
    out.push_back(child_id);
    cluster_parts(child.asE(), out, depth + 1);
  }
}

template <typename Wanted>
inline EntityID part_with(const Entity &entity) {
  std::vector<EntityID> parts;
  cluster_parts(entity, parts);
  EntityID fallback = -1;
  for (EntityID part_id : parts) {
    const OptEntity part = UICollectionHolder::getEntityForID(part_id);
    if (!part.valid() || !part.asE().has<Wanted>())
      continue;
    // A checkbox's label is a hit target and its indicator is the tab
    // stop; both toggle, but only one of them is the control.
    if (!part.asE().has<SkipWhenTabbing>())
      return part_id;
    if (fallback < 0)
      fallback = part_id;
  }
  return fallback;
}

inline bool takes_input(const Entity &entity) {
  return entity.has_any<HasClickListener, HasDragListener,
                        HasLeftRightListener>() &&
         !entity.has<DoesNotTakeFocus>() && !entity.hasTag(UITag::DrawOnly);
}

// Where a press goes, or -1 when this element hasn't got one to offer.
// A text field's click listener positions the caret from the pointer, so
// replaying it with wherever the mouse happens to be parked would be a
// lie; a field takes focus instead. A tray's listener only forwards to
// its selected child from a system that has already run by the time an
// action drains, so the segments and stars are the pressable things.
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
  // A text input's proxy names its field, and set_focus follows it.
  if (entity.has<FocusProxy>() || takes_input(entity))
    return entity.id;
  std::vector<EntityID> parts;
  cluster_parts(entity, parts);
  EntityID fallback = -1;
  for (EntityID part_id : parts) {
    const OptEntity part = UICollectionHolder::getEntityForID(part_id);
    if (!part.valid() || !takes_input(part.asE()))
      continue;
    if (!part.asE().has<SkipWhenTabbing>() &&
        !part.asE().get<UIComponent>().skip_when_tabbing)
      return part_id;
    if (fallback < 0)
      fallback = part_id;
  }
  return fallback;
}

inline bool reachable(const Entity &entity) {
  return entity.has<UIComponent>() &&
         entity.get<UIComponent>().was_rendered_to_screen &&
         !entity.get<UIComponent>().should_hide && !entity.has<ShouldHide>() &&
         !ui::detail::in_inert_subtree(entity);
}

} // namespace detail

// Queue an action the way the platform does. This is also the harness's
// door: a test can press what a screen reader would press and check the
// widget moved, without a window or a pointer. False when the element
// isn't in the published tree or doesn't offer that action, which is the
// answer a disabled button and a line of text both give.
inline bool perform(std::uint64_t identity, Action action) {
  const Element *element = detail::find_identity(tree(), identity);
  if (!element || !element->enabled)
    return false;
  const bool offered = action == Action::Press      ? element->pressable
                       : action == Action::Focus    ? element->focusable
                                                    : element->adjustable;
  if (!offered)
    return false;
  {
    std::lock_guard<std::mutex> lock(detail::queue_mutex());
    // Bounded, like every other queue a native callback can fill: an
    // assistive technology leaning on increment while the app is idle
    // shouldn't build up a replay burst for whenever it wakes.
    if (detail::queue().size() >= 64)
      return false;
    detail::queue().emplace_back(identity, action);
  }
  // An on-demand frame loop is asleep until somebody says otherwise, and
  // a press nobody drains until an unrelated frame happens is a press
  // that looks ignored.
  frame_loop::request_frame();
  return true;
}
inline std::size_t pending_actions() {
  std::lock_guard<std::mutex> lock(detail::queue_mutex());
  return detail::queue().size();
}

namespace detail {

inline bool queue_from_platform(std::uint64_t identity, int action) {
  switch (action) {
  case AH_AT_PRESS:
    return perform(identity, Action::Press);
  case AH_AT_INCREMENT:
    return perform(identity, Action::Increment);
  case AH_AT_DECREMENT:
    return perform(identity, Action::Decrement);
  case AH_AT_FOCUS:
    return perform(identity, Action::Focus);
  default:
    return false;
  }
}

// Focus for a tray child is the tray's, with that child selected: a
// segment isn't a tab stop, and putting keyboard focus on one directly
// would leave the arrow keys with nothing driving them.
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
      // Before the navigation system has rebuilt its list, its rule is the
      // one below: direct children that can be clicked, in tree order.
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
inline void drain(UIContext<InputAction> &ctx) {
  std::vector<std::pair<std::uint64_t, Action>> pending;
  {
    std::lock_guard<std::mutex> lock(queue_mutex());
    pending = std::move(queue());
    queue().clear();
  }
  for (const auto &[identity, action] : pending) {
    // By handle, not by id: a screen change between the press and the
    // drain can retire the widget and hand its slot to another one, and
    // that other one shouldn't get pressed for it.
    OptEntity found = UICollectionHolder::resolve(unpack(identity));
    if (!found.valid())
      continue;
    Entity &entity = found.asE();
    // The tree may be a frame old, so the guards HandleClicks applies get
    // asked again here rather than trusted from when it was published.
    if (!reachable(entity) || is_disabled(entity) ||
        !ctx.is_input_allowed(entity.id))
      continue;
    const AccessibleRole role = entity.has<HasAccessibility>()
                                    ? entity.get<HasAccessibility>().role
                                    : AccessibleRole::None;

    if (action == Action::Focus) {
      EntityID tray_id = -1;
      if (focus_through_tray(entity, tray_id))
        ctx.set_focus(tray_id, FocusSource::Explicit);
      else if (const EntityID target = focus_target(entity); target >= 0)
        ctx.set_focus(target, FocusSource::Explicit);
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
    // The keyboard press HandleClicks would have made: focus first, then
    // the callback, then the flag the next build reads.
    if (const EntityID focus = focus_target(entity); focus >= 0) {
      EntityID tray_id = -1;
      if (focus_through_tray(entity, tray_id))
        ctx.set_focus(tray_id, FocusSource::Explicit);
      else
        ctx.set_focus(focus, FocusSource::Explicit);
    }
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
    // Hidden and inert take their subtree with them. An input gate doesn't:
    // a modal is a descendant of the root it blocks, so a gated ancestor
    // still has to be walked through to reach the dialog on top of it.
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
      // A label stamps a name and no role. That's the ordinary text on a
      // screen, and a bridge that only exposed roles would read a settings
      // page as a list of controls with nothing saying what they're for.
      role = AccessibleRole::Text;
      emit = !suppress_text && !accessible_is_blank(name);
    }
    if (emit && role == AccessibleRole::Group &&
        accessible_is_blank(name) &&
        accessible_is_blank(semantics->description))
      emit = false; // an unnamed group is layout, not a thing to land on
    if (emit && role == AccessibleRole::Image && accessible_is_blank(name))
      emit = false; // and an unnamed image is decoration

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
    element.handle = UICollectionHolder::handle_for(entity);
    element.identity = pack(element.handle);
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

  // Keyboard focus sits on a part or a tray more often than on the element
  // that carries the semantics, so it resolves the way the focus ring does
  // -- a tray's selected child, then up to the nearest thing that's
  // actually in the tree -- without the ring's rules about whether anyone
  // has interacted yet or whether the pointer gave the focus.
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
  switch (role) {
  case AccessibleRole::Button:
    return AH_AT_BUTTON;
  case AccessibleRole::Checkbox:
    return AH_AT_CHECKBOX;
  case AccessibleRole::Radio:
    return AH_AT_RADIO;
  case AccessibleRole::Slider:
    return AH_AT_SLIDER;
  case AccessibleRole::Switch:
    return AH_AT_SWITCH;
  case AccessibleRole::Stepper:
    return AH_AT_STEPPER;
  case AccessibleRole::Dropdown:
    return AH_AT_DROPDOWN;
  case AccessibleRole::TextInput:
    return AH_AT_TEXT_INPUT;
  case AccessibleRole::Group:
    return AH_AT_GROUP;
  case AccessibleRole::Image:
    return AH_AT_IMAGE;
  case AccessibleRole::ProgressBar:
    return AH_AT_PROGRESS;
  case AccessibleRole::Tab:
    return AH_AT_TAB_GROUP;
  case AccessibleRole::Link:
    return AH_AT_LINK;
  case AccessibleRole::Text:
  case AccessibleRole::None:
    return AH_AT_TEXT;
  }
  return AH_AT_TEXT;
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

// Resolve this frame into elements, after first replaying whatever the
// platform asked for since the last one. Run it after the post-layout
// systems: layout, visibility, tab order and tray selection all have to be
// final, and HandleClicks has to be past or it clears a replayed press.
//
// Reading order is tree order. Render layers don't reorder it, because a
// popover painted over a page still belongs where the app built it, and
// document order is what every other toolkit's accessibility tree uses.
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

// Put the published tree in front of the platform. A null window is the
// backend's own where a backend can name one (sokol); a raylib app passes
// raylib::GetWindowHandle() (with AFTER_HOURS_ENABLE_MACOS_ACCESSIBILITY and one
// .mm of its own; see the seam), and a panel passes whatever it owns.
// False off macOS, without an adapter compiled in, off the main thread, or when
// the pointer isn't the kind of thing it was said to be -- and the tree is
// still there for a caller driving a platform of its own.
inline bool apply(void *native_window = nullptr) {
  return detail::sync(native_window, AH_AT_WINDOW);
}
inline bool apply_to_view(void *native_view) {
  return native_view && detail::sync(native_view, AH_AT_VIEW);
}

// What the last sync changed in the platform's objects. Zeroes for a frame
// where nothing moved, which is how a test can hold this to not churning.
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

// After the post-layout systems -- in practice, registered as an update
// system after ui::setup() has registered its own. This is publish() and
// apply() with a system's name on them; a frame that's already yours can
// call those directly instead.
template <typename InputAction>
struct PublishAccessibilityBridge : System<UIContext<InputAction>> {
  void *native_window = nullptr;
  bool sync_platform = true;
  accessibility_bridge::FrameTransform frame_transform;

  void for_each_with(Entity &, UIContext<InputAction> &ctx, float) override {
    accessibility_bridge::publish(ctx, frame_transform);
    if (sync_platform)
      accessibility_bridge::apply(native_window);
  }
};

} // namespace afterhours::ui
