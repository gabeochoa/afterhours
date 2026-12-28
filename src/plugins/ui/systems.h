#pragma once

#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <vector>

#include "../../ecs.h"
#include "../../logging.h"
#include "../../rect.h"
#include "../../rounded_clip.h"
#include "../animation/spring.h"
#include "../autolayout.h"
#include "../clipboard.h"
#include "../input_system.h"
#include "../window_manager.h"
#include "components.h"
#include "context.h"
#include "entity_management.h"
#include "selectable_text.h"
#include "text_measure.h"
#include "fmt/format.h"
#include "theme.h"
#include "ui_collection.h"
#if __has_include(<magic_enum/magic_enum.hpp>)
#include <magic_enum/magic_enum.hpp>
#else
#include "../../../vendor/magic_enum/magic_enum.hpp"
#endif

namespace afterhours {

namespace ui {

namespace detail {
static inline RectangleType intersect_rects(const RectangleType &a,
                                            const RectangleType &b) {
  return rect::intersection(a, b);
}

// Every container that clips this entity: itself when it declares hidden
// overflow, then each scroll or clip ancestor, auto-overflow views that do
// not need scrolling excluded. An element that declares Overflow::Hidden
// clips its own drawing too, not just its children's, because its label is
// drawn as part of the element; scroll views are excluded from that half
// since their rect IS the viewport. include_self=false is for the focus
// ring, which is painted around the element and must not be eaten by it.
template <typename Fn>
static inline void for_each_clip_container(const Entity &entity,
                                           bool include_self, Fn &&fn) {
  if (!entity.has<UIComponent>())
    return;
  if (include_self && entity.has<HasClipChildren>() &&
      !entity.has<HasScrollView>())
    fn(entity);
  EntityID pid = entity.get<UIComponent>().parent;
  int guard = 0;
  while (pid >= 0 && guard < 64) {
    OptEntity opt_parent = UICollectionHolder::getEntityForID(pid);
    if (!opt_parent.valid())
      break;
    Entity &parent = opt_parent.asE();
    if (parent.has_any<HasScrollView, HasClipChildren>()) {
      const bool idle_auto =
          parent.has<HasScrollView>() &&
          parent.get<HasScrollView>().auto_overflow &&
          !parent.get<HasScrollView>().needs_scroll_y() &&
          !parent.get<HasScrollView>().needs_scroll_x();
      if (!idle_auto)
        fn(parent);
    }
    if (!parent.has<UIComponent>())
      break;
    pid = parent.get<UIComponent>().parent;
    ++guard;
  }
}

static inline RectangleType clip_container_rect(const Entity &container) {
  RectangleType rect = container.get<UIComponent>().rect();
  if (container.has<HasUIModifiers>())
    rect = container.get<HasUIModifiers>().apply_modifier(rect);
  return rect;
}

// Intersect ALL clip rects, which handles arbitrary nesting. The one source
// of truth used by both render (rendering.h scissor) and hit-testing below,
// so a row scissored out of a scroll viewport is also not clickable. Returns
// {true, rect} if any clip container was found, {false, {}} otherwise.
static inline std::pair<bool, RectangleType>
compute_intersected_clip_rect(const Entity &entity, bool include_self = true) {
  bool found = false;
  RectangleType result = {};
  for_each_clip_container(entity, include_self, [&](const Entity &c) {
    const RectangleType rect =
        resolve_matrix_transform(c)
            ? screen_bounds(c, c.get<UIComponent>().rect())
            : apply_ancestor_transform(c, clip_container_rect(c));
    result = found ? intersect_rects(result, rect) : rect;
    found = true;
  });
  // A backend with no mask shader still has to clip something. The box
  // round each inset is the honest version of that: hard-edged, and
  // wider than the quad at the corners, but never the whole widget
  // leaking through a reveal that was supposed to hide it.
  if (!clip_masks_supported())
    for (const ClipMask &mask : clip_masks(entity)) {
      const RectangleType box = screen_bounds(entity, mask.rect);
      result = found ? intersect_rects(result, box) : box;
      found = true;
    }
  return {found, result};
}

// The rounded shape a widget clips its children to, if it declared one:
// the same radius and corner bits as its fill. An auto-overflow scroll
// view that does not need to scroll clips nothing, rectangle or otherwise.
// A rotated subtree is not this clip's: with_rotated_clip() sends it
// through the detour that can say turned corners, and without the opt-in
// it keeps its rectangle.
static inline std::optional<RoundedClipShape>
rounded_clip_shape(const Entity &entity) {
  // Auto overflow has no HasClipChildren -- whether it clips is dynamic
  // -- so a scroll view counts on its own, as it does for the rectangle.
  if (!entity.has<UIComponent>() ||
      !entity.has_any<HasClipChildren, HasScrollView>() ||
      !entity.has<HasRoundedCorners>())
    return std::nullopt;
  if (entity.has<HasScrollView>()) {
    const HasScrollView &sv = entity.get<HasScrollView>();
    if (sv.auto_overflow && !sv.needs_scroll_y() && !sv.needs_scroll_x())
      return std::nullopt;
  }
  RectangleType rect = entity.get<UIComponent>().rect();
  const auto matrix = resolve_matrix_transform(entity);
  if (!matrix) {
    if (entity.has<HasUIModifiers>())
      rect = entity.get<HasUIModifiers>().apply_modifier(rect);
    if (resolve_world_transform(entity, rect).rotation != 0.f)
      return std::nullopt;
    rect = apply_ancestor_transform(entity, rect);
  }
  const HasRoundedCorners &corners = entity.get<HasRoundedCorners>();
  const float radius = rounded_rect::radius_for_roundness(
      rect, resolve_roundness(corners.radius_px, corners.roundness, rect));
  const auto shaped = resolve_corner_shape(corners, rect);
  if ((shaped ? !shaped->radii.any()
              : radius <= 0.f || corners.rounded_corners.none()) ||
      !(rect.width > 0.f) || !(rect.height > 0.f))
    return std::nullopt;
  return RoundedClipShape{rect, radius, corners.rounded_corners,
                          std::max(8, corners.segments), shaped,
                          matrix.value_or(Transform2D{})};
}

// Every rounded clip above an entity, for a hit test that has to agree
// with what was painted: a corner nobody can see is not clickable.
static inline bool point_in_rounded_clips(const Entity &entity, float x,
                                          float y) {
  if (!entity.has<UIComponent>())
    return true;
  EntityID pid = entity.get<UIComponent>().parent;
  for (int guard = 0; pid >= 0 && guard < 64; ++guard) {
    OptEntity parent = UICollectionHolder::getEntityForID(pid);
    if (!parent.valid() || !parent.asE().has<UIComponent>())
      break;
    if (const auto shape = rounded_clip_shape(parent.asE());
        shape && !shape->contains({x, y}))
      return false;
    pid = parent.asE().get<UIComponent>().parent;
  }
  return true;
}

// The same containers as shapes. A container that asked for a rotated clip
// contributes the rectangle it actually paints, corners included; every
// other one contributes the axis-aligned rect its scissor always used, so
// opting one card in does not quietly change what its ancestors clip to.
struct ClipChain {
  std::vector<RotatedClipShape> shapes;
  [[nodiscard]] bool exact() const {
    for (const auto &shape : shapes)
      if (shape.rotation != 0.f || shape.exact)
        return true;
    return false;
  }
  [[nodiscard]] bool contains(Vector2Type point) const {
    for (const auto &shape : shapes)
      if (!shape.contains(point))
        return false;
    return true;
  }
  bool operator==(const ClipChain &) const = default;
};

static inline ClipChain clip_chain(const Entity &entity,
                                   bool include_self = true) {
  ClipChain chain;
  for_each_clip_container(entity, include_self, [&](const Entity &c) {
    if (const auto matrix = resolve_matrix_transform(c)) {
      // A scissor says scale and translation exactly. Skew, rotation in
      // a matrix chain, and perspective need the detour, whether or not
      // the caller also asked for a rotated clip.
      const bool axis_aligned =
          std::abs(matrix->m[1]) < 1e-9f && std::abs(matrix->m[3]) < 1e-9f &&
          matrix->is_affine();
      RotatedClipShape shape{c.get<UIComponent>().rect(), 0.f, 0.f, 8, {}};
      shape.transform = *matrix;
      shape.exact = !axis_aligned;
      if (c.has<HasClipChildren>() && c.get<HasClipChildren>().rotated &&
          c.has<HasRoundedCorners>()) {
        const auto &corners = c.get<HasRoundedCorners>();
        shape.roundness =
            resolve_roundness(corners.radius_px, corners.roundness, shape.rect);
        shape.segments = corners.segments;
        shape.corners = corners.get();
        shape.corner_shape = resolve_corner_shape(corners, shape.rect);
        shape.exact = true;
      }
      chain.shapes.push_back(shape);
      return;
    }
    const RectangleType rect = clip_container_rect(c);
    if (!c.has<HasClipChildren>() || !c.get<HasClipChildren>().rotated) {
      chain.shapes.push_back(
          RotatedClipShape{apply_ancestor_transform(c, rect), 0.f, 0.f, 8, {}});
      return;
    }
    const WorldTransform world = resolve_world_transform(c, rect);
    RotatedClipShape shape{world.rect, world.rotation, 0.f, 8, {}};
    if (c.has<HasRoundedCorners>()) {
      const auto &corners = c.get<HasRoundedCorners>();
      shape.roundness =
          resolve_roundness(corners.radius_px, corners.roundness, world.rect);
      shape.segments = corners.segments;
      shape.corners = corners.get();
      shape.corner_shape = resolve_corner_shape(corners, world.rect);
    }
    chain.shapes.push_back(shape);
  });
  return chain;
}

// Clip a hit-test rect to the entity's effective clip viewport, so a widget
// scissored out of a scroll view is not clickable outside it. No-op when the
// entity has no clip ancestor.
static inline RectangleType clip_hit_rect(const Entity &entity,
                                          RectangleType rect) {
  auto [has_clip, clip] = compute_intersected_clip_rect(entity);
  return has_clip ? intersect_rects(rect, clip) : rect;
}

// The rect a hit test must use: translation, then scroll, then the scroll
// viewport clip. One helper so that whoever decides which element was hit and
// whoever fires its callback can never disagree about where it is.
static inline bool in_inert_subtree(const Entity &entity) {
  const Entity *current = &entity;
  for (int depth = 0; depth < 64; ++depth) {
    if (current->has<Inert>())
      return true;
    if (!current->has<UIComponent>())
      return false;
    OptEntity parent =
        UICollectionHolder::getEntityForID(current->get<UIComponent>().parent);
    if (!parent.valid())
      return false;
    current = &parent.asE();
  }
  return false;
}

// Nearest ancestor (not self) that can drag: it may claim a press that
// started on a child once the pointer moves past the drag threshold.
static inline EntityID nearest_drag_ancestor(EntityID id) {
  OptEntity cur = UICollectionHolder::getEntityForID(id);
  for (int depth = 0; cur.valid() && depth < 64; ++depth) {
    if (!cur.asE().has<UIComponent>()) return -1;
    OptEntity parent =
        UICollectionHolder::getEntityForID(cur.asE().get<UIComponent>().parent);
    if (!parent.valid()) return -1;
    if (parent.asE().has<HasDragListener>()) return parent.asE().id;
    cur = parent;
  }
  return -1;
}

// The panel this entity belongs to, itself included. Ancestry rather than
// a copied flag, so a reused imm entity cannot keep last frame's camera.
struct WorldPlacement {
  EntityID panel = -1;
  WorldAnchor anchor;
  [[nodiscard]] bool in_world() const { return panel >= 0; }
};
static inline WorldPlacement world_placement(const Entity &entity) {
  const Entity *current = &entity;
  for (int depth = 0; depth < 64; ++depth) {
    if (current->has<HasWorldAnchor>())
      return {current->id,
              static_cast<const WorldAnchor &>(
                  current->get<HasWorldAnchor>())};
    if (!current->has<UIComponent>())
      return {};
    OptEntity parent = UICollectionHolder::getEntityForID(
        current->get<UIComponent>().parent);
    if (!parent.valid())
      return {};
    current = &parent.asE();
  }
  return {};
}
static inline bool in_world_panel(const Entity &entity) {
  return world_placement(entity).in_world();
}
// A screen pointer in the coordinates this entity was laid out in. Draw and
// hit testing have to share this one conversion or they drift apart at
// every zoom but 1.
static inline Vector2Type pointer_in_entity_space(const Entity &entity,
                                                  Vector2Type screen) {
  const WorldPlacement place = world_placement(entity);
  return place.in_world() ? place.anchor.camera.screen_to_world(screen)
                          : screen;
}

static inline RectangleType expanded_hit_rect(const Entity &entity,
                                              const UIComponent &component) {
  RectangleType rect = component.rect();
  if (entity.has<HasHitExpand>()) {
    const HasHitExpand &pad = entity.get<HasHitExpand>();
    rect.x -= pad.pad_x;
    rect.y -= pad.pad_y;
    rect.width += pad.pad_x * 2.f;
    rect.height += pad.pad_y * 2.f;
  }
  return rect;
}

static inline RectangleType hit_rect(const Entity &entity,
                                     const UIComponent &component) {
  if (resolve_matrix_transform(entity))
    return clip_hit_rect(
        entity, screen_bounds(entity, expanded_hit_rect(entity, component)));
  RectangleType rect = component.rect();
  if (entity.has<HasUIModifiers>())
    rect = entity.get<HasUIModifiers>().apply_modifier(rect);
  if (entity.has<HasHitExpand>()) {
    const HasHitExpand &pad = entity.get<HasHitExpand>();
    rect.x -= pad.pad_x;
    rect.y -= pad.pad_y;
    rect.width += pad.pad_x * 2.f;
    rect.height += pad.pad_y * 2.f;
  }
  rect = apply_ancestor_transform(entity, rect);
  return clip_hit_rect(entity, rect);
}

static inline bool point_in_hit_rect(const Entity &entity,
                                     const UIComponent &component,
                                     const input::MousePosition &screen_pos,
                                     float extra_pad = 0.f) {
  const Vector2Type mapped =
      pointer_in_entity_space(entity, {screen_pos.x, screen_pos.y});
  const input::MousePosition pos{mapped.x, mapped.y};
  const auto in_clips = [&] {
    const ClipChain chain = clip_chain(entity);
    if (chain.exact() && rotated_clip_supported()) {
      if (!chain.contains({pos.x, pos.y}))
        return false;
    } else {
      auto [has_clip, clip] = compute_intersected_clip_rect(entity);
      if (has_clip && !is_mouse_inside(pos, clip))
        return false;
    }
    if (!point_in_rounded_clips(entity, pos.x, pos.y))
      return false;
    const Entity *current = &entity;
    for (int depth = 0; depth < 64; ++depth) {
      if (current->has<HasClipPath>()) {
        Vector2Type point{pos.x, pos.y};
        if (const auto matrix = resolve_matrix_transform(*current)) {
          const auto inv = matrix->inverse();
          if (!inv)
            return false;
          const auto local = inv->try_map(point);
          if (!local)
            return false;
          point = *local;
        }
        if (!clip_path_contains(clip_path_layout_points(*current), point))
          return false;
      }
      if (!current->has<UIComponent>())
        break;
      OptEntity parent = UICollectionHolder::getEntityForID(
          current->get<UIComponent>().parent);
      if (!parent.valid())
        break;
      current = &parent.asE();
    }
    return true;
  };
  if (!in_clips())
    return false;
  // A matrix chain answers by taking the pointer back into layout space,
  // where the widget is still a rectangle. Click hysteresis grows that
  // layout rect; the clips above don't grow, and still win.
  if (const auto matrix = resolve_matrix_transform(entity)) {
    const auto inv = matrix->inverse();
    if (!inv)
      return false;
    const auto local = inv->try_map({pos.x, pos.y});
    RectangleType rect = expanded_hit_rect(entity, component);
    if (extra_pad > 0.f) {
      rect.x -= extra_pad;
      rect.y -= extra_pad;
      rect.width += extra_pad * 2.f;
      rect.height += extra_pad * 2.f;
    }
    if (!local || !is_mouse_inside({local->x, local->y}, rect))
      return false;
    for (const ClipMask &mask : clip_masks(entity))
      if (!is_mouse_inside({local->x, local->y}, mask.rect))
        return false;
    return true;
  }
  RectangleType rect = component.rect();
  if (entity.has<HasUIModifiers>())
    rect = entity.get<HasUIModifiers>().apply_modifier(rect);
  if (entity.has<HasHitExpand>()) {
    const HasHitExpand &pad = entity.get<HasHitExpand>();
    rect.x -= pad.pad_x;
    rect.y -= pad.pad_y;
    rect.width += pad.pad_x * 2.f;
    rect.height += pad.pad_y * 2.f;
  }
  // Click hysteresis, expanded before the transform so a rotated widget
  // grows along its own axes. The clip below still wins: a row scrolled out
  // of its viewport does not get to keep a press.
  if (extra_pad > 0.f) {
    rect.x -= extra_pad;
    rect.y -= extra_pad;
    rect.width += extra_pad * 2.f;
    rect.height += extra_pad * 2.f;
  }
  const WorldTransform world = resolve_world_transform(entity, rect);
  rect = world.rect;
  input::MousePosition flat = pos;
  if (world.rotation == 0.f)
    return is_mouse_inside(flat, rect);
  HasUIModifiers rotated;
  rotated.rotation = world.rotation;
  rotated.origin_x = 0.5f;
  rotated.origin_y = 0.5f;
  return rotated.contains_rotated(rect, flat.x, flat.y);
}

// The pointer in an entity's layout space, for anything that maps it onto
// its own geometry (a slider track, a text selection). Unchanged when the
// chain carries no matrix, because those callers already work in the
// moved rect the legacy path hands them.
static inline std::optional<Vector2Type>
pointer_in_layout(const Entity &entity, Vector2Type screen) {
  const auto matrix = resolve_matrix_transform(entity);
  if (!matrix)
    return std::nullopt;
  const auto inv = matrix->inverse();
  if (!inv)
    return std::nullopt;
  return inv->try_map(pointer_in_entity_space(entity, screen));
}

} // namespace detail

/// Singleton component that caches entity mappings for fast lookups during
/// UI tree traversal. Populated once per frame by BuildUIEntityMapping system.
struct UIEntityMappingCache : BaseComponent {
  std::vector<Entity *> components;

  // Whether `id` maps to a live entity in this frame's mapping. A stale child
  // id (e.g. a child cleaned up while its parent still lists it) is NOT
  // contained, so callers can skip it instead of dereferencing null in to_ent.
  [[nodiscard]] bool contains(EntityID id) const {
    return id >= 0 && static_cast<size_t>(id) < components.size() &&
           components[id] != nullptr;
  }

  Entity &to_ent(EntityID id) {
    if (id < 0 || static_cast<size_t>(id) >= components.size() ||
        components[id] == nullptr) {
      log_error("UIEntityMappingCache: entity {} not in mapping", id);
    }
    return *components[id];
  }

  UIComponent &to_cmp(EntityID id) {
    return to_ent(id).template get<UIComponent>();
  }
};

/// System that builds the entity mapping cache once per frame.
/// Must run before RunAutoLayout and TrackIfComponentWillBeRendered.
struct BuildUIEntityMapping : System<> {
  // All the work is in once(); the per-entity pass would visit every entity
  // and do nothing (the base for_each_with is empty).
  bool should_iterate() const override { return false; }

  virtual void once(float) override {
    auto *cache = EntityHelper::get_singleton_cmp<UIEntityMappingCache>();
    if (!cache) {
      return;
    }

    auto &ui_coll = UICollectionHolder::get().collection;
    auto ui_entities = EntityQuery(ui_coll, {.ignore_temp_warning = true})
                           .whereHasComponent<UIComponent>()
                           .gen();

    EntityID max_id = 0;
    for (Entity &entity : ui_entities) {
      max_id = std::max(max_id, entity.id);
    }

    cache->components.assign(static_cast<size_t>(max_id) + 1, nullptr);
    for (Entity &entity : ui_entities) {
      cache->components[entity.id] = &entity;
    }
  }
};

template <typename InputAction>
struct BeginUIContextManager : System<UIContext<InputAction>> {
  using InputBits = UIContext<InputAction>::InputBitset;

  // TODO this should live inside input_system
  // but then it would require magic_enum as a dependency
  InputBits inputs_as_bits(const std::vector<input::ActionDone> &inputs) const {
    InputBits output;
    for (auto &input : inputs) {
      if (input.amount_pressed <= 0.f)
        continue;
      output[magic_enum::enum_index<InputAction>(
                 static_cast<InputAction>(input.action))
                 .value()] = true;
    }
    return output;
  }

  virtual void for_each_with(Entity &entity, UIContext<InputAction> &context,
                             float dt) override {
    context.render_cmds.clear();
    context.world_occluders.clear();
    context.focus_order.clear();
    context.dt = dt;
    context.frame_index++;
    context.last_action = InputAction::None;
    context.last_action_modifiers = 0;
    // Before anything builds UI, so teardown cannot free what is iterating.
    context.run_deferred();
    // Apply theme defaults first. begin_frame drops whatever theme the last
    // frame's screen set and restores the app's own, so a per-screen theme
    // cannot leak forward.
    auto &theme_defaults = imm::ThemeDefaults::get();
    theme_defaults.begin_frame();
    context.theme = theme_defaults.get_theme();

    context.mouse.update(dt, context.hot_id);
    // Nothing has claimed focus yet this frame.
    context.focus_source = FocusSource::Grab;
    // A click on the already-focused widget does not move focus, so
    // set_focus never sees it.
    if (context.mouse.just_pressed) {
      context.has_interacted = true;
    }

    {
      input::PossibleInputCollector inpc = input::get_input_collector();
      if (inpc.has_value()) {
        context.all_actions = inputs_as_bits(inpc.inputs());
        context.all_actions_repeat = inputs_as_bits(inpc.inputs_pressed_repeat());
        for (auto &actions_done : inpc.inputs_pressed()) {
          context.last_action = static_cast<InputAction>(actions_done.action);
          context.last_action_modifiers = actions_done.required_modifiers;
        }
      }
    }

    // Update screen dimensions for font size resolution
    {
      Entity &res_entity = EntityHelper::get_singleton<
          window_manager::ProvidesCurrentResolution>();
      auto &res = res_entity.get<window_manager::ProvidesCurrentResolution>()
                      .current_resolution;
      context.screen_width = static_cast<float>(res.width);
      context.screen_height = static_cast<float>(res.height);
    }

    // Save previous frame's state for animations before resetting
    context.prev_hot_id = context.hot_id;
    context.prev_active_id = context.active_id;
    context.hot_id = context.ROOT;
  }
};

struct ClearVisibity : System<UIComponent> {
  virtual void for_each_with(Entity &, UIComponent &cmp, float) override {
    cmp.was_rendered_to_screen = false;
  }
};

struct ClearUIComponentChildren : System<UIComponent> {
  virtual void for_each_with(Entity &, UIComponent &cmp, float) override {
    cmp.children.clear();
  }
};

/// Returns the element's rect with translate offsets applied (the actual
/// on-screen position). Use this instead of cmp.rect() when you need the
/// final rendered position including with_translate() offsets.
static RectangleType get_final_rect(const Entity &entity,
                                    const UIComponent &cmp) {
  RectangleType r = cmp.rect();
  if (entity.has<HasUIModifiers>()) {
    r = entity.get<HasUIModifiers>().apply_modifier(r);
  }
  return r;
}

static void print_debug_autolayout_tree(Entity &entity, UIComponent &cmp,
                                        size_t tab = 0) {
  for (size_t i = 0; i < tab; i++)
    std::cout << "  ";

  std::cout << "ID:" << cmp.id << " ";

  if (entity.has<UIComponentDebug>())
    std::cout << "[" << entity.get<UIComponentDebug>().name() << "] ";

  std::cout << "Rect(" << cmp.rect().x << "," << cmp.rect().y << " "
            << cmp.rect().width << "x" << cmp.rect().height << ") ";

  // Show translate offset and final position when modifiers are present
  if (entity.has<HasUIModifiers>()) {
    auto &mods = entity.get<HasUIModifiers>();
    if (mods.translate_x != 0.f || mods.translate_y != 0.f) {
      auto final_r = get_final_rect(entity, cmp);
      std::cout << "Translate(" << mods.translate_x << "," << mods.translate_y
                << ") ";
      std::cout << "FinalPos(" << final_r.x << "," << final_r.y << ") ";
    }
  }

  std::cout << "Computed(" << cmp.computed[Axis::X] << "x"
            << cmp.computed[Axis::Y] << ") ";

  std::cout << "RelPos(" << cmp.computed_rel[Axis::X] << ","
            << cmp.computed_rel[Axis::Y] << ") ";

  std::cout << "Padding(" << cmp.computed_padd[Axis::left] << ","
            << cmp.computed_padd[Axis::top] << ","
            << cmp.computed_padd[Axis::right] << ","
            << cmp.computed_padd[Axis::bottom] << ") ";

  std::cout << "Margin(" << cmp.computed_margin[Axis::left] << ","
            << cmp.computed_margin[Axis::top] << ","
            << cmp.computed_margin[Axis::right] << ","
            << cmp.computed_margin[Axis::bottom] << ") ";

  std::cout << "Desired(" << cmp.desired[Axis::X] << "," << cmp.desired[Axis::Y]
            << ") ";

  if (cmp.absolute)
    std::cout << "[ABS] ";

  std::cout << std::endl;

  for (EntityID child_id : cmp.children) {
    print_debug_autolayout_tree(AutoLayout::to_ent_static(child_id),
                                AutoLayout::to_cmp_static(child_id), tab + 1);
  }
}

/// Publishes the frame's theme, so layout sees it and not only colour does.
/// Those readers cannot reach a UIContext, so they go through ThemeDefaults.
template <typename InputAction>
struct PublishContextTheme : System<UIContext<InputAction>> {
  virtual void for_each_with(Entity &, UIContext<InputAction> &context,
                             float) override {
    imm::ThemeDefaults::get().theme = context.theme;
  }
};

struct RunAutoLayout : System<AutoLayoutRoot, UIComponent> {
  UIEntityMappingCache *cache = nullptr;
  window_manager::Resolution resolution;

  virtual void once(float) override {
    cache = EntityHelper::get_singleton_cmp<UIEntityMappingCache>();

    Entity &e = EntityHelper::get_singleton<
        window_manager::ProvidesCurrentResolution>();

    resolution =
        e.get<window_manager::ProvidesCurrentResolution>().current_resolution;
  }

  virtual void for_each_with(Entity &, AutoLayoutRoot &, UIComponent &cmp,
                             float) override {
    if (!cache) {
      return; // Cache not ready yet
    }

    auto &styling_defaults = imm::UIStylingDefaults::get();
    bool enable_grid = styling_defaults.enable_grid_snapping;

    const Theme &theme = imm::ThemeDefaults::get().theme;
    float ui_scale = theme.ui_scale;

    std::vector<UIComponent *> dirty;
    const std::function<void(UIComponent &)> collect = [&](UIComponent &w) {
      if (w.size_dirty)
        dirty.push_back(&w);
      for (EntityID child : w.children) {
        auto opt = UICollectionHolder::getEntityForID(child);
        if (opt.valid() && opt.asE().has<UIComponent>())
          collect(opt.asE().get<UIComponent>());
      }
    };
    collect(cmp);
    bool scoped = cmp.laid_out && !dirty.empty();
    for (UIComponent *w : dirty)
      scoped = scoped && w->absolute;
    if (scoped) {
      for (UIComponent *w : dirty)
        AutoLayout::autolayout_subtree(*w, resolution, cache->components, enable_grid,
                                       ui_scale, theme.text_inset.x * ui_scale,
                                       theme.text_scale);
    } else {
      AutoLayout::autolayout(cmp, resolution, cache->components, enable_grid,
                             ui_scale, theme.text_inset.x * ui_scale,
                             theme.text_scale);
      cmp.laid_out = true;
    }
    const std::function<void(UIComponent &)> clear = [&](UIComponent &w) {
      w.size_dirty = false;
      for (EntityID child : w.children) {
        auto opt = UICollectionHolder::getEntityForID(child);
        if (opt.valid() && opt.asE().has<UIComponent>())
          clear(opt.asE().get<UIComponent>());
      }
    };
    clear(cmp);
  }
};

inline Vector2Type measure_scroll_content(const UIComponent &cmp, const HasScrollView &scroll) {
  // How children stack, not how we scroll: a scrolling column is a column.
  const Axis main = static_cast<bool>(cmp.flex_direction & FlexDirection::Row)
                        ? Axis::X
                        : Axis::Y;
  const Axis cross = main == Axis::X ? Axis::Y : Axis::X;

  float first = std::numeric_limits<float>::max();
  float last = std::numeric_limits<float>::lowest();
  float cross_first = std::numeric_limits<float>::max();
  float cross_last = std::numeric_limits<float>::lowest();
  float out_of_flow = 0.f;
  float span = 0.f;
  for (EntityID child_id : cmp.children) {
    OptEntity child_opt = UICollectionHolder::getEntityForID(child_id);
    if (!child_opt.valid())
      continue;
    Entity &child = child_opt.asE();
    if (!child.has<UIComponent>())
      continue;
    const UIComponent &c = child.get<UIComponent>();
    span = std::max(span, c.computed[cross] + c.computed_margin[cross]);
    if (c.should_hide) {
      out_of_flow += c.computed[main] + c.computed_margin[main];
      continue;
    }
    first = std::min(first, c.computed_rel[main]);
    last = std::max(last, c.computed_rel[main] + c.computed[main] +
                              c.computed_margin[main]);
    cross_first = std::min(cross_first, c.computed_rel[cross]);
    cross_last = std::max(cross_last, c.computed_rel[cross] +
                                          c.computed[cross] +
                                          c.computed_margin[cross]);
  }
  if (last > first) {
    const Axis main_start = main == Axis::X ? Axis::left : Axis::top;
    const Axis cross_start = cross == Axis::X ? Axis::left : Axis::top;
    first = std::min(first, cmp.computed_rel[main] +
                                cmp.computed_margin[main_start] +
                                cmp.computed_padd[main_start]);
    cross_first = std::min(cross_first, cmp.computed_rel[cross] +
                                            cmp.computed_margin[cross_start] +
                                            cmp.computed_padd[cross_start]);
    if (cross_last > cross_first)
      span = cross_last - cross_first;
  }
  const float extent = (last > first ? last - first : 0.f) + out_of_flow;

  Vector2Type content = main == Axis::X ? Vector2Type{extent, span}
                                        : Vector2Type{span, extent};
  // A virtualized list did not build every row, but the scroll range is
  // still the whole list's.
  content.x += scroll.unbuilt_content_size.x + cmp.computed_padd[Axis::X];
  content.y += scroll.unbuilt_content_size.y + cmp.computed_padd[Axis::Y];

  return content;
}

/// Measures each scroll view's viewport and content size. After RunAutoLayout,
/// which now positions overflowing children itself rather than stacking them.
struct MeasureScrollViews : System<HasScrollView, UIComponent> {
  virtual void for_each_with(Entity &, HasScrollView &scroll, UIComponent &cmp,
                             float) override {
    // Not built this frame: children are cleared for every widget each
    // frame, so measuring now would read zero content and the clamp would
    // zero a live offset (hanabi #163). Keep last frame's measurement. A
    // view emptied while visible keeps its offset until it has children
    // again, when the clamp applies as usual.
    if (cmp.children.empty() &&
        (scroll.content_size.x > 0.f || scroll.content_size.y > 0.f))
      return;
    RectangleType parent_rect = cmp.rect();
    scroll.viewport_size = {parent_rect.width, parent_rect.height};

    const bool is_row_layout = static_cast<bool>(cmp.flex_direction & FlexDirection::Row);
    scroll.content_size = measure_scroll_content(cmp, scroll);

    // Only here, not in the render path: this
    // moves the offset, and doing it twice a frame would move it twice.
    if (scroll.anchor_scroll && !is_row_layout)
      apply_scroll_anchor(scroll, cmp, parent_rect.y);

    scroll.clamp_scroll();
  }

private:
  // Where a child sits inside the content, top of its margin box, measured
  // from the top of the content rather than the top of the screen.
  static float child_y_in_content(const UIComponent &child_cmp,
                                  float container_y) {
    return child_cmp.rect().y - child_cmp.computed_margin[Axis::top] -
           container_y;
  }

  // Keep whatever is at the top of the viewport at the top of the viewport.
  //
  // scroll_offset counts pixels from the top of the content, so inserting
  // anything above the fold leaves the same pixel showing older content and
  // the view appears to jump. Nothing reports such an insertion, so instead
  // pin a child and watch where it lands: if it moved, everything above it
  // changed size by that much, and following it holds the view still.
  static void apply_scroll_anchor(HasScrollView &scroll, UIComponent &cmp,
                                  float container_y) {
    auto child_top = [&](EntityID child_id) -> std::optional<float> {
      OptEntity child_opt = UICollectionHolder::getEntityForID(child_id);
      if (!child_opt.valid() || !child_opt.asE().has<UIComponent>())
        return std::nullopt;
      return child_y_in_content(child_opt.asE().get<UIComponent>(),
                                container_y);
    };

    if (scroll.has_anchor_item_key) {
      for (EntityID child_id : cmp.children) {
        auto key = imm::ui_element_key(child_id);
        if (!key || *key != scroll.anchor_item_key)
          continue;
        if (auto now = child_top(child_id)) {
          const float moved = *now - scroll.anchor_child_y;
          if (moved != 0.f) {
            scroll.scroll_offset.y += moved;
            scroll.scroll_target.y += moved;
            scroll.last_eased_offset = scroll.scroll_offset;
          }
        }
        break;
      }
    } else if (scroll.anchor_child != -1) {
      if (auto now = child_top(scroll.anchor_child)) {
        const float moved = *now - scroll.anchor_child_y;
        if (moved != 0.f) {
          scroll.scroll_offset.y += moved;
          scroll.scroll_target.y += moved;
          scroll.last_eased_offset = scroll.scroll_offset;
        }
      }
    }

    // Re-pin for next frame, against the offset as it now stands: the topmost
    // child the viewport still shows.
    scroll.anchor_child = -1;
    scroll.has_anchor_item_key = false;
    for (EntityID child_id : cmp.children) {
      OptEntity child_opt = UICollectionHolder::getEntityForID(child_id);
      if (!child_opt.valid() || !child_opt.asE().has<UIComponent>())
        continue;
      const UIComponent &child_cmp = child_opt.asE().get<UIComponent>();
      const float top = child_y_in_content(child_cmp, container_y);
      const float bottom = top + child_cmp.computed[Axis::Y] +
                           child_cmp.computed_margin[Axis::top] +
                           child_cmp.computed_margin[Axis::bottom];
      if (bottom > scroll.scroll_offset.y) {
        scroll.anchor_child = child_id;
        scroll.anchor_child_y = top;
        if (auto key = imm::ui_element_key(child_id)) {
          scroll.anchor_item_key = *key;
          scroll.has_anchor_item_key = true;
        }
        break;
      }
    }
  }
};

template <typename InputAction>
struct TrackIfComponentWillBeRendered : System<UIContext<InputAction>> {
  UIEntityMappingCache *cache = nullptr;

  virtual void once(float) override {
    cache = EntityHelper::get_singleton_cmp<UIEntityMappingCache>();
  }

  void set_visibility(UIComponent &cmp) {
    // Early exit if already processed or hidden
    if (cmp.was_rendered_to_screen || cmp.should_hide)
      return;

    // Process children first (bottom-up approach for better early exits)
    for (EntityID child : cmp.children) {
      // Skip stale child ids (child cleaned up while still listed in the
      // parent) — otherwise to_cmp->to_ent dereferences a null mapping slot.
      if (!cache->contains(child))
        continue;
      set_visibility(cache->to_cmp(child));
    }

    // Only mark visible if component has valid dimensions
    if (cmp.width() >= 0 && cmp.height() >= 0) {
      cmp.was_rendered_to_screen = true;
    }
  }

  virtual void for_each_with(Entity &, UIContext<InputAction> &context,
                             float) override {
    if (!cache) {
      return; // Cache not ready yet
    }

    // Only mark entities as visible if they were queued for render this frame.
    // This ensures that UI elements from inactive screens (which don't call
    // their div/button functions) are not marked as visible.
    for (const auto &cmd : context.render_cmds) {
      OptEntity opt_ent = UICollectionHolder::getEntityForID(cmd.id);
      if (!opt_ent.valid())
        continue;
      Entity &ent = opt_ent.asE();
      if (ent.has<UIComponent>()) {
        set_visibility(ent.get<UIComponent>());
      }
    }
  }
};

template <typename InputAction>
struct EndUIContextManager : System<UIContext<InputAction>> {
  virtual void for_each_with(Entity &, UIContext<InputAction> &context,
                             float) override {
    if (context.focus_id == context.ROOT || context.focus_id == context.FAKE)
      return;

    if (context.mouse.left_down) {
      if (context.is_active(context.ROOT)) {
        context.set_active(context.FAKE);
      }
    } else {
      context.set_active(context.ROOT);
    }
    if (!context.focused_ids.contains(context.focus_id)) {
      EntityID target = context.ROOT;
      if (context.prev_focus_index >= 0 && !context.focus_order.empty()) {
        const auto slot = std::min(
            static_cast<std::size_t>(context.prev_focus_index),
            context.focus_order.size() - 1);
        target = context.focus_order[slot];
      }
      context.set_focus(target, FocusSource::Grab);
    }
    const auto it = std::find(context.focus_order.begin(),
                              context.focus_order.end(), context.focus_id);
    context.prev_focus_index =
        context.focus_id == context.ROOT || it == context.focus_order.end()
            ? -1
            : static_cast<int>(it - context.focus_order.begin());
    context.focused_ids.clear();

    if (auto *text_cache =
            EntityHelper::get_singleton_cmp<ui::TextMeasureCache>()) {
      text_cache->end_frame();
    }
  }
};

template <typename InputAction>
struct ComputeVisualFocusId : System<UIContext<InputAction>> {
  virtual void for_each_with(Entity &, UIContext<InputAction> &context,
                             float) override {
    auto *ctx = &context;
    // FollowsMostRecentInput: when the mouse moved this frame, take focus (and
    // thus the ring, derived below) to the hovered widget. A parked mouse leaves
    // keyboard focus alone; empty space (hot_id==ROOT) leaves the ring put. Runs
    // here because hot_id is final and focused_ids is populated (HandleTabbing),
    // so EndUIContextManager won't drop the newly-set focus.
    // ...unless something claimed focus on purpose this frame. This system runs
    // after every user system, so without the check a game's own keyboard nav
    // is undone the same frame whenever the cursor happens to rest on a widget.
    if (ctx->theme.highlight_mode == HighlightMode::FollowsMostRecentInput &&
        ctx->focus_source != FocusSource::Explicit &&
        ctx->mouse.moved_this_frame && ctx->hot_id != ctx->ROOT) {
      const OptEntity hot = UICollectionHolder::getEntityForID(ctx->hot_id);
      if (hot.has_value() && can_be_focused(*ctx, hot.asE()) &&
          hot.asE().is_missing<DoesNotTakeFocus>())
        ctx->set_focus(ctx->hot_id, FocusSource::Pointer);
    }
    ctx->visual_focus_id = ctx->ROOT;
    if (!ctx->has_interacted)
      return;
    // :focus-visible: pointer-given focus draws no ring. Exempt
    // FollowsMostRecentInput, where driving the ring with the mouse is the
    // mode's whole point.
    if (ctx->theme.highlight_mode == HighlightMode::Split &&
        !ctx->focus_visible())
      return;
    if (ctx->focus_id == ctx->ROOT || ctx->focus_id == ctx->FAKE)
      return;
    OptEntity focused = UICollectionHolder::getEntityForID(ctx->focus_id);
    if (!focused.has_value())
      return;
    Entity &fe = focused.asE();
    // If focused entity has HasTray, show focus on the selected child
    if (fe.has<ui::HasTray>()) {
      const auto &tray = fe.get<ui::HasTray>();
      if (!tray.navigable_children.empty()) {
        int idx = std::clamp(tray.selection_index, 0,
                             (int)tray.navigable_children.size() - 1);
        ctx->visual_focus_id = tray.navigable_children[idx];
        return;
      }
    }
    // climb to nearest FocusClusterRoot if member of a cluster
    Entity *current = &fe;
    int guard = 0;
    while (current->has<ui::InFocusCluster>()) {
      const UIComponent &cmp = current->get<UIComponent>();
      if (cmp.parent < 0 || ++guard > 64)
        break;
      Entity &parent = UICollectionHolder::getEntityForIDEnforce(cmp.parent);
      if (parent.has<ui::FocusClusterRoot>()) {
        ctx->visual_focus_id = parent.id;
        return;
      }
      current = &parent;
    }
    ctx->visual_focus_id = fe.id;
  }
};

inline float focus_scroll_delta(float start, float extent, float viewport_start,
                                float viewport_extent) {
  if (start < viewport_start) return start - viewport_start;
  if (start + extent > viewport_start + viewport_extent)
    return std::min(start - viewport_start,
                    start + extent - viewport_start - viewport_extent);
  return 0.f;
}

// Bring any entity into view in each scrollable ancestor (smallest scroll
// that shows it fully, per enabled axis). This is the general scroll_to the
// keyboard-focus reveal uses; call it directly for tab strips, carousels and
// lists instead of nudging scroll_offset by hand.
inline void scroll_to_entity(const Entity &entity) {
  if (!entity.has<UIComponent>()) return;
  const auto &cmp = entity.get<UIComponent>();
  EntityID parent_id = cmp.parent;
  int guard = 0;
  while (parent_id >= 0 && ++guard <= 64) {
    auto parent = UICollectionHolder::getEntityForID(parent_id);
    if (!parent.valid() || !parent->template has<UIComponent>()) return;
    const auto &parent_cmp = parent->template get<UIComponent>();
    parent_id = parent_cmp.parent;
    if (!parent->template has<HasScrollView>()) continue;
    auto &scroll = parent->template get<HasScrollView>();
    auto target = detail::apply_ancestor_transform(entity, cmp.rect());
    if (entity.has<HasUIModifiers>())
      target = entity.get<HasUIModifiers>().apply_modifier(target);
    const auto viewport = detail::apply_ancestor_transform(parent.asE(), parent_cmp.rect());
    if (scroll.horizontal_enabled)
      scroll.scroll_offset.x += focus_scroll_delta(target.x, target.width, viewport.x, viewport.width);
    if (scroll.vertical_enabled)
      scroll.scroll_offset.y += focus_scroll_delta(target.y, target.height, viewport.y, viewport.height);
    scroll.scroll_target = scroll.scroll_offset;
    scroll.clamp_scroll();
  }
}

template <typename InputAction>
void reveal_focused_component(UIContext<InputAction> &context) {
  auto opt = UICollectionHolder::getEntityForID(context.visual_focus_id);
  if (!opt.valid() || !opt->template has<UIComponent>()) return;
  scroll_to_entity(opt.asE());
}

template <typename InputAction> struct RevealKeyboardFocus : System<> {
  EntityID previous_focus = -1;
  EntityID previous_visual = -1;

  bool should_iterate() const override { return false; }

  void once(float) override {
    auto *context = EntityHelper::get_singleton_cmp<UIContext<InputAction>>();
    if (!context) return;
    if (previous_focus == context->focus_id && previous_visual == context->visual_focus_id) return;
    previous_focus = context->focus_id;
    previous_visual = context->visual_focus_id;
    if (context->focus_source == FocusSource::Pointer) return;
    reveal_focused_component(*context);
  }
};

// TODO i like this but for Tags, i wish
// the user of this didnt have to add UIComponent to their for_each_with
template <typename... Components>
struct SystemWithUIContext : System<UIComponent, Components...> {};

// Decides which single element the mouse is over, before any widget acts on
// it. Runs ahead of HandleClicks and HandleDrags, which used to resolve this
// inline per entity in iteration order -- so whoever happened to be visited
// first won, and a control nested inside a clickable row could never fire.
//
// Sets both hot and active, which is what makes the rest work: is_mouse_press
// requires is_hot AND is_active, so once they name the same element, only that
// element can activate. Same rule Dear ImGui uses -- ActiveId is only ever
// granted to an item that is already hovered, never claimed independently.
template <typename InputAction>
struct ResolveHitTarget : SystemWithUIContext<> {
  UIContext<InputAction> *context = nullptr;

  virtual void once(float) override {
    context = EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    resolve();
  }

  // Separate from once() so it can be driven with a context assigned directly,
  // without a registered singleton -- which is how the tests reach it.
  void resolve() {
    if (!context)
      return;
    if (context->pointer_is_owned_externally()) {
      context->set_hot(context->ROOT);
      context->set_active(context->ROOT);
      return;
    }

    Resolution resolution;
    resolution.screen = context->ROOT;
    resolution.world = context->ROOT;
    occluders.clear();
    for (const auto &o : context->world_occluders)
      occluders.push_back({o.camera, o.z, o.rect, 0.f});
    for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
      if (!e || !e->has<UIComponent>() || !e->has<HasWorldAnchor>())
        continue;
      RectangleType rect = e->get<UIComponent>().rect();
      float rotation = 0.f;
      const auto matrix = detail::resolve_matrix_transform(*e);
      if (!matrix) {
        if (e->has<HasUIModifiers>()) {
          rect = e->get<HasUIModifiers>().apply_modifier(rect);
          rotation = e->get<HasUIModifiers>().rotation;
        }
        rect = detail::apply_ancestor_transform(*e, rect);
      }
      const auto &anchor = e->get<HasWorldAnchor>();
      occluders.push_back({anchor.camera, anchor.z, rect, rotation,
                           matrix.value_or(Transform2D{})});
    }

    // Pre-order is paint order, so a later visit is drawn on top. Walked over
    // the tree rather than the entity array because array order is creation
    // order, which drifts from tree order as imm entities are reused.
    for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
      if (!e || !e->has<UIComponent>())
        continue;
      if (e->get<UIComponent>().parent != -1)
        continue;
      visit(*e, resolution);
    }

    // Screen UI is chrome over the canvas, so it takes the pointer first
    // however the layers read. Within the world, z decides.
    EntityID winner =
        resolution.screen != context->ROOT ? resolution.screen
                                           : resolution.world;

    // Past the drag threshold, a draggable ancestor claims the press from
    // its child, so the child keeps taps and the parent gets drags.
    if (context->mouse.left_down && context->mouse.press_moved) {
      const EntityID drag_parent =
          detail::nearest_drag_ancestor(context->active_id);
      if (drag_parent != context->ROOT)
        context->set_active(drag_parent);
    }

    const EntityID locked_active = context->active_id;
    const bool hot_locked = context->mouse.left_down &&
                            locked_active != context->ROOT &&
                            locked_active != context->FAKE;
    // Opt-in hysteresis: a pressed widget stays hot a little past its edge,
    // stops being hot once you have clearly dragged away, and takes the click
    // back if you return. Without it the press stays hot however far you go,
    // so a button you abandoned still looks pressed.
    if (const auto pad = context->theme.click_hysteresis_px;
        pad.has_value() && locked_active != context->ROOT &&
        locked_active != context->FAKE) {
      OptEntity active = UICollectionHolder::getEntityForID(locked_active);
      const bool inside =
          active.valid() && active.asE().has<UIComponent>() &&
          is_candidate(active.asE(), active.asE().get<UIComponent>()) &&
          detail::point_in_hit_rect(active.asE(),
                                    active.asE().get<UIComponent>(),
                                    context->mouse.pos, std::max(*pad, 0.f));
      if (context->mouse.left_down) {
        // Nothing else becomes hot mid-press either way.
        context->set_hot(inside ? locked_active : context->ROOT);
        return;
      }
      if (inside)
        winner = locked_active; // released in the margin: still its click
    }
    context->set_hot(hot_locked ? locked_active : winner);
    // The condition active_if_mouse_inside used: claim on press only, and
    // never steal from a press already in flight. active deliberately persists
    // across frames (BeginUIContextManager resets hot_id but not active_id),
    // which is what keeps press-and-hold and drags alive once the cursor
    // leaves the element. While the button stays down, hot is locked to that
    // active element; the release frame has left_down false, so click
    // resolution sees the real element under the pointer again.
    if (winner != context->ROOT && context->mouse.left_down &&
        context->is_active(context->ROOT))
      context->set_active(winner);
  }

  virtual void for_each_with(Entity &, UIComponent &, float) override {
    // All the work happens in once(); this needs the whole tree at once.
  }

private:
  // Every guard HandleClicks applies before it would fire, so resolution and
  // firing agree on who is eligible.
  bool is_candidate(const Entity &e, const UIComponent &cmp) const {
    if (!e.has_any<HasClickListener, HasDragListener, HasSelectableText,
                   Hoverable>())
      return false;
    // Opted out of hit-testing entirely: the element behind it wins instead.
    if (e.has<IgnorePointerEvents>() || e.hasTag(UITag::DrawOnly) ||
        detail::in_inert_subtree(e))
      return false;
    if (!cmp.was_rendered_to_screen)
      return false;
    if (cmp.should_hide || e.has<ShouldHide>())
      return false;
    return context->is_input_allowed(e.id);
  }

  struct Occluder {
    WorldCamera camera;
    float z = 0.f;
    RectangleType rect{};
    float rotation = 0.f;
    Transform2D transform;
  };
  std::vector<Occluder> occluders;
  struct Resolution {
    EntityID screen = -1;
    int screen_layer = std::numeric_limits<int>::min();
    EntityID world = -1;
    float world_z = -std::numeric_limits<float>::infinity();
    int world_layer = std::numeric_limits<int>::min();
  };

  bool covered(float z) const {
    for (const auto &o : occluders) {
      if (o.z <= z)
        continue;
      const Vector2Type p = o.camera.screen_to_world(
          {context->mouse.pos.x, context->mouse.pos.y});
      if (!o.transform.is_identity()) {
        const auto inv = o.transform.inverse();
        const auto local = inv ? inv->try_map(p) : std::nullopt;
        if (local && local->x >= o.rect.x && local->y >= o.rect.y &&
            local->x <= o.rect.x + o.rect.width &&
            local->y <= o.rect.y + o.rect.height)
          return true;
        continue;
      }
      HasUIModifiers mods;
      mods.rotation = o.rotation;
      if (mods.contains_rotated(o.rect, p.x, p.y))
        return true;
    }
    return false;
  }

  void visit(Entity &entity, Resolution &resolution) {
    UIComponent &cmp = entity.get<UIComponent>();

    if (is_candidate(entity, cmp) &&
        detail::point_in_hit_rect(entity, cmp, context->mouse.pos)) {
      const detail::WorldPlacement place = detail::world_placement(entity);
      if (!place.in_world()) {
        // >= rather than >: on a tie the later visit is painted on top.
        if (cmp.render_layer >= resolution.screen_layer) {
          resolution.screen_layer = cmp.render_layer;
          resolution.screen = entity.id;
        }
      } else if (!covered(place.anchor.z) &&
                 (place.anchor.z > resolution.world_z ||
                  (place.anchor.z == resolution.world_z &&
                   cmp.render_layer >= resolution.world_layer))) {
        resolution.world_z = place.anchor.z;
        resolution.world_layer = cmp.render_layer;
        resolution.world = entity.id;
      }
    }

    for (EntityID child_id : cmp.children) {
      OptEntity child = UICollectionHolder::getEntityForID(child_id);
      if (child.has_value() && child.asE().has<UIComponent>())
        visit(child.asE(), resolution);
    }
  }
};

template <typename InputAction>
struct HandleClicks : SystemWithUIContext<ui::HasClickListener> {
  UIContext<InputAction> *context;

  virtual void once(float) override {
    this->context =
        EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    // this->include_derived_children = true;
  }

  virtual ~HandleClicks() {}

  virtual void for_each_with(Entity &entity, UIComponent &component,
                             HasClickListener &hasClickListener, float) {
    hasClickListener.down = false;

    if (!component.was_rendered_to_screen)
      return;

    if (component.should_hide || entity.has<ShouldHide>())
      return;

    if (is_disabled(entity))
      return;

    // No hit test here: ResolveHitTarget has already picked the single
    // topmost element and pointed both hot and active at it, so
    // mouse_activates below is true for that element and nothing else.

    if (context->has_focus(entity.id) &&
        context->pressed(InputAction::WidgetPress)) {
      context->set_focus(entity.id);
      hasClickListener.cb(entity);
      hasClickListener.down = true;
    }

    // Under a draggable ancestor a press is not yet a click: it may become
    // the parent's drag, so fire only on a release that stayed a tap.
    const bool under_drag_parent =
        detail::nearest_drag_ancestor(entity.id) != context->ROOT;
    if (!under_drag_parent && context->mouse_activates(entity.id)) {
      if (entity.is_missing<DoesNotTakeFocus>())
        context->set_focus(entity.id, FocusSource::Pointer);
      hasClickListener.cb(entity);
      hasClickListener.down = true;
    }
    if (under_drag_parent && context->mouse.just_released &&
        context->is_active(entity.id) && context->is_hot(entity.id) &&
        !context->mouse.press_moved) {
      if (entity.is_missing<DoesNotTakeFocus>())
        context->set_focus(entity.id, FocusSource::Pointer);
      hasClickListener.cb(entity);
      hasClickListener.down = true;
    }

    // No recursion into children: run_systems_on_ui_entities visits every
    // entity carrying HasClickListener, so a child is already reached on its
    // own. The recursion this replaces processed each one a second time.
  }
};

// Helper function to check if a point is inside an entity's rect (including
// children)
inline bool is_point_inside_entity_tree(EntityID entity_id,
                                        const input::MousePosition &pos) {
  OptEntity opt = UICollectionHolder::getEntityForID(entity_id);
  if (!opt.has_value())
    return false;

  Entity &entity = opt.asE();
  if (!entity.has<UIComponent>())
    return false;

  const UIComponent &cmp = entity.get<UIComponent>();

  if (detail::point_in_hit_rect(entity, cmp, pos))
    return true;

  // Check children recursively
  for (EntityID child_id : cmp.children) {
    if (is_point_inside_entity_tree(child_id, pos))
      return true;
  }

  return false;
}

template <typename InputAction>
struct InputExclusivitySystem
    : SystemWithUIContext<tags::All<UITag::InputExclusivity>> {
  UIContext<InputAction> *context = nullptr;
  std::vector<std::string> active_gates;

  virtual ~InputExclusivitySystem() {}

  virtual void once(float) override {
    context = EntityHelper::get_singleton_cmp<UIContext<InputAction>>();
    if (!context)
      return;
    // Remove all gates from last frame
    for (const auto &name : active_gates) {
      context->remove_input_gate(name);
    }
    active_gates.clear();
  }

  virtual void for_each_with(Entity &entity, UIComponent &component,
                             float) override {
    if (!context)
      return;
    if (!component.was_rendered_to_screen)
      return;
    EntityID eid = entity.id;
    std::string gate_name = fmt::format("input_exclusivity_{}", eid);
    context->add_input_gate(gate_name, [eid](EntityID id) {
      if (id == static_cast<EntityID>(-1))
        return true;
      return is_entity_in_ui_tree(eid, id);
    });
    active_gates.push_back(gate_name);

    // Clear stale hot/active outside the exclusive tree
    if (context->hot_id != context->ROOT &&
        !is_entity_in_ui_tree(eid, context->hot_id)) {
      context->hot_id = context->ROOT;
    }
    if (context->active_id != context->ROOT &&
        context->active_id != context->FAKE &&
        !is_entity_in_ui_tree(eid, context->active_id)) {
      context->active_id = context->ROOT;
    }
  }

private:
  // Check if search_id is a descendant of root_id in the UI entity tree
  static bool is_entity_in_ui_tree(EntityID root_id, EntityID search_id) {
    if (root_id == search_id)
      return true;
    OptEntity opt = UICollectionHolder::getEntityForID(root_id);
    if (!opt.has_value())
      return false;
    Entity &entity = opt.asE();
    if (!entity.has<UIComponent>())
      return false;
    const UIComponent &cmp = entity.get<UIComponent>();
    for (EntityID child_id : cmp.children) {
      if (is_entity_in_ui_tree(child_id, search_id))
        return true;
    }
    return false;
  }
};

template <typename InputAction>
struct CloseDropdownOnClickOutside : System<HasDropdownState, UIComponent> {
  UIContext<InputAction> *context;
  bool prev_mouse_down = false;
  bool should_close_dropdowns = false;
  input::MousePosition click_pos;

  virtual void once(float) override {
    this->context =
        EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();

    // Detect click: mouse was down last frame, now it's up
    should_close_dropdowns = prev_mouse_down && !context->mouse.left_down;
    click_pos = context->mouse.pos;

    // Track mouse state for next frame
    prev_mouse_down = context->mouse.left_down;
  }

  virtual void for_each_with(Entity &entity, HasDropdownState &dropdownState,
                             UIComponent &, float) override {
    // Only process open dropdowns
    if (!dropdownState.on)
      return;

    // Only process if a click just happened
    if (!should_close_dropdowns)
      return;

    // Check if the click was inside this dropdown or any of its children
    if (is_point_inside_entity_tree(entity.id, click_pos))
      return;

    // Click was outside - close the dropdown
    dropdownState.on = false;
  }
};

// Single source of truth for "can this widget take focus?" - shared by
// HandleTabbing and the FollowsMostRecentInput hover arbitration so the two can
// never drift. Focusable <=> has a click, drag or left/right listener, not SkipWhenTabbing,
// not ShouldHide, was rendered this frame, and input is allowed.
template <typename InputAction>
bool can_be_focused(UIContext<InputAction> &ctx, const Entity &e) {
  return !e.hasTag(UITag::DrawOnly) && ctx.is_tab_focusable(e);
}

template <typename InputAction> struct HandleTabbing : SystemWithUIContext<> {
  UIContext<InputAction> *context;

  virtual void once(float) override {
    this->context =
        EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    if (!context)
      return;
    context->focus_order = context->build_tab_order();
    for (EntityID id : context->focus_order)
      context->focused_ids.insert(id);
    if (!context->focus_order.empty())
      context->try_to_grab(context->focus_order.front());
  }

  virtual ~HandleTabbing() {}

  virtual void for_each_with(Entity &entity, UIComponent &,
                             float) override {
    if (!can_be_focused(*context, entity))
      return;

    // Valid things to tab to...
    context->try_to_grab(entity.id);
    context->process_tabbing(entity.id);
  }
};

template <typename InputAction>
struct DispatchShortcuts : System<UIContext<InputAction>> {
  virtual void for_each_with(Entity &, UIContext<InputAction> &context,
                             float) override {
    if (context.last_action == InputAction::None)
      return;
    context.dispatch_focused_shortcut(context.last_action);
  }
};
template <typename InputAction>
struct HandleTrayNavigation : SystemWithUIContext<ui::HasTray> {
  UIContext<InputAction> *context;

  virtual void once(float) override {
    context = EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
  }

  virtual void for_each_with(Entity &entity, UIComponent &component,
                             HasTray &tray, float dt) {
    if (!component.was_rendered_to_screen)
      return;

    // Rebuild navigable children list each frame
    tray.navigable_children.clear();
    for (auto child_id : component.children) {
      auto child_opt = UICollectionHolder::getEntityForID(child_id);
      if (!child_opt.has_value())
        continue;
      Entity &child = child_opt.asE();
      // Mark all children as skip-tabbing
      child.addComponentIfMissing<SkipWhenTabbing>();
      // Only navigable if it has a click listener and is rendered
      if (child.has<HasClickListener>() && child.has<UIComponent>() &&
          child.get<UIComponent>().was_rendered_to_screen &&
          !is_disabled(child)) {
        tray.navigable_children.push_back(child_id);
      }
    }

    if (tray.navigable_children.empty())
      return;

    // Clamp selection index
    int count = (int)tray.navigable_children.size();
    tray.selection_index = std::clamp(tray.selection_index, 0, count - 1);

    // Follow the mouse. Tray children are SkipWhenTabbing, so the usual
    // hover/click focus paths cannot reach them -- without this, clicking or
    // hovering an item leaves selection_index on the previous one and the next
    // arrow press jumps somewhere unrelated.
    for (int i = 0; i < count; i++) {
      const EntityID cid = tray.navigable_children[(size_t)i];
      if (cid != context->hot_id)
        continue;
      auto child_opt = UICollectionHolder::getEntityForID(cid);
      const bool clicked = child_opt.has_value() &&
                           child_opt.asE().has<HasClickListener>() &&
                           child_opt.asE().get<HasClickListener>().down;
      if (clicked || context->mouse.moved_this_frame)
        tray.selection_index = i;
      break;
    }

    if (!context->has_focus(entity.id))
      return;

    // Determine axis from flex direction
    bool horizontal = (component.flex_direction == FlexDirection::Row);

    // Arrow key navigation with key repeat
    auto fwd = horizontal ? InputAction::WidgetRight : InputAction::WidgetDown;
    auto bck = horizontal ? InputAction::WidgetLeft : InputAction::WidgetUp;

    int dir = 0;
    bool held = context->is_held_down(fwd) || context->is_held_down(bck);

    if (context->pressed(fwd)) {
      dir = 1;
      tray.repeat_timer = 0.f;
      tray.was_held = false;
    } else if (context->pressed(bck)) {
      dir = -1;
      tray.repeat_timer = 0.f;
      tray.was_held = false;
    } else if (held) {
      tray.repeat_timer += dt;
      float threshold =
          tray.was_held ? tray.repeat_interval : tray.repeat_delay;
      if (tray.repeat_timer >= threshold) {
        tray.repeat_timer -= threshold;
        tray.was_held = true;
        // Determine direction from whichever key is held
        dir = context->is_held_down(fwd) ? 1 : -1;
      }
    } else {
      tray.repeat_timer = 0.f;
      tray.was_held = false;
    }

    if (dir != 0) {
      tray.selection_index = (tray.selection_index + dir + count) % count;
      tray.navigation_delta += dir;
      // Keyboard movement inside a tray is keyboard focus, ring included,
      // even when the tray only held focus because it was grabbed first.
      context->set_focus(entity.id, FocusSource::Explicit);
    }

    // WidgetPress activates selected child
    // The tray's own HasClickListener is handled by HandleClicks (which runs
    // before this system). If HandleClicks set the tray's .down flag, we
    // propagate that activation to the currently selected child.
    if (entity.has<HasClickListener>() && entity.get<HasClickListener>().down) {
      auto sel_opt = UICollectionHolder::getEntityForID(
          tray.navigable_children[tray.selection_index]);
      if (sel_opt.has_value()) {
        Entity &sel = sel_opt.asE();
        if (sel.has<HasClickListener>()) {
          sel.get<HasClickListener>().cb(sel);
          sel.get<HasClickListener>().down = true;
        }
      }
    }
  }
};

template <typename InputAction>
struct HandleDrags : SystemWithUIContext<ui::HasDragListener> {
  UIContext<InputAction> *context;

  virtual void once(float) override {
    this->context =
        EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
  }
  virtual ~HandleDrags() {}

  virtual void for_each_with(Entity &entity, UIComponent &,
                             HasDragListener &hasDragListener, float) override {
    // ResolveHitTarget grants active on the press. Deliberately not gated on
    // the hit target below: a drag has to keep firing once the cursor leaves
    // the handle, which is exactly what active persisting across frames buys.

    // `down` is how a caller outside the callback -- an imm widget rebuilding
    // next frame -- asks "is this being dragged". It was never written, so
    // anyone polling it got false forever.
    hasDragListener.down = false;

    // No WidgetPress branch: drag callbacks read the mouse. Arrows own keys.
    if (context->is_active(entity.id)) {
      if (entity.is_missing<DoesNotTakeFocus>())
        context->set_focus(entity.id, FocusSource::Pointer);
      hasDragListener.down = true;
      hasDragListener.cb(entity);
    }
  }
};

template <typename InputAction>
struct HandleSelectableText : SystemWithUIContext<ui::HasSelectableText> {
  UIContext<InputAction> *context = nullptr;
  float now_ = 0.f;

  virtual void once(float dt) override {
    context = EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    if (!context)
      return;
    now_ += dt;

    if (context->text_selection_entity != context->ROOT) {
      OptEntity owner =
          UICollectionHolder::getEntityForID(context->text_selection_entity);
      if (!owner.valid() || !owner.asE().template has<HasSelectableText>())
        context->clear_text_selection();
    }

    if constexpr (magic_enum::enum_contains<InputAction>("TextCopy")) {
      if (context->has_selection() && context->pressed(InputAction::TextCopy))
        clipboard::set_text(context->selected_text());
    }

    if (context->mouse.just_pressed &&
        context->active_id != context->text_selection_entity)
      context->clear_text_selection();
  }

  virtual void for_each_with(Entity &entity, UIComponent &component,
                             HasSelectableText &selectable, float) override {
    if (!component.was_rendered_to_screen || component.should_hide ||
        entity.has<ShouldHide>())
      return;
    if (!entity.has<HasLabel>())
      return;

    const bool pressed_here =
        context->mouse.just_pressed && context->is_active(entity.id);
    const bool dragging_here =
        context->mouse.left_down && !context->mouse.just_pressed &&
        context->is_active(entity.id) &&
        context->text_selection_entity == entity.id;
    if (!pressed_here && !dragging_here)
      return;

    const HasLabel &label = entity.get<HasLabel>();
    if (label.label.empty())
      return;

    // Under a matrix the glyphs are laid out in layout space and the
    // pointer comes back to them; mapping a screen pointer onto a scaled
    // rect with unscaled font metrics selects the wrong character.
    const std::optional<Vector2Type> layout_pointer =
        detail::pointer_in_layout(
            entity, {context->mouse.pos.x, context->mouse.pos.y});
    RectangleType rect = component.rect();
    if (!layout_pointer) {
      if (entity.has<HasUIModifiers>())
        rect = entity.get<HasUIModifiers>().apply_modifier(rect);
      rect = detail::apply_ancestor_transform(entity, rect);
    }
    const Vector2Type inset =
        resolve_text_inset(context->theme, label.text_inset);
    const std::string font_name = component.resolved_font_name();
    const float screen_h =
        context->screen_height > 0.f ? context->screen_height : 720.f;
    const float screen_w =
        context->screen_width > 0.f ? context->screen_width : 1280.f;
    const float ui_scale = imm::ThemeDefaults::get().theme.ui_scale;
    const float font_size =
        resolve_to_pixels(component.font_size, screen_h,
                          component.resolved_scaling_mode, ui_scale, screen_h,
                          screen_w);
    const float spacing = 1.f + label.letter_spacing;
    auto measure = [&](const auto &s) {
      return measure_text_line(std::string(s), font_name, font_size, spacing,
                               label.effects())
          .x;
    };
    float line_height =
        label.line_height.has_value()
            ? resolve_to_pixels(*label.line_height, screen_h,
                                component.resolved_scaling_mode, ui_scale,
                                screen_h, screen_w)
            : measure_text_line("Ag", font_name, font_size, spacing).y;
    if (line_height <= 0.f)
      line_height = font_size;
    if (line_height <= 0.f)
      return;

    // Mirrors detail::apply_text_offset in rendering.h, which this header
    // cannot see: Right moves only the right edge, Center shifts the box.
    RectangleType shifted = rect;
    shifted.y += label.text_y_offset;
    if (label.alignment == TextAlignment::Right)
      shifted.width = std::max(0.f, shifted.width + label.text_x_offset);
    else if (label.alignment == TextAlignment::Center)
      shifted.x += label.text_x_offset;
    else {
      shifted.x += label.text_x_offset;
      shifted.width = std::max(0.f, shifted.width - label.text_x_offset);
    }
    const float wrap_width = label.text_overflow == TextOverflow::Wrap
                                 ? std::max(0.f, shifted.width - 2.f * inset.x)
                                 : 1e9f;
    selectable_text::refresh_layout(selectable, label.label, wrap_width,
                                    font_size, line_height,
                                    label.text_effects.scale_x(), measure);

    const Vector2Type origin{
        shifted.x + inset.x,
        shifted.y +
            std::max(0.f, (rect.height - selectable.layout.total_height()) *
                              0.5f)};
    const Vector2Type pointer = layout_pointer.value_or(
        detail::pointer_in_entity_space(
            entity, {context->mouse.pos.x, context->mouse.pos.y}));
    const Vector2Type local{pointer.x - origin.x, pointer.y - origin.y};
    const float avail = std::max(0.f, shifted.width - 2.f * inset.x);
    const size_t pos = selectable_text::offset_at(
        selectable.layout, label.label, local, line_height, label.alignment,
        avail, measure);

    if (pressed_here) {
      const bool shift = input::is_key_down(keys::LEFT_SHIFT) ||
                         input::is_key_down(keys::RIGHT_SHIFT);
      text_selection::Selection sel;
      if (context->text_selection_entity == entity.id)
        sel = context->label_text_selection;
      const int streak =
          text_selection::register_click(selectable.clicks, now_, pos);
      selectable_text::apply_click(sel, label.label, pos, streak, shift);
      context->set_text_selection(entity.id, sel.anchor, sel.cursor);
    } else {
      context->set_text_selection(entity.id,
                                  context->label_text_selection.anchor, pos);
    }
  }
};

template <typename InputAction>
struct HandleLeftRight : SystemWithUIContext<ui::HasLeftRightListener> {
  UIContext<InputAction> *context;

  virtual void once(float) override {
    this->context =
        EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    // this->include_derived_children = true;
  }
  virtual ~HandleLeftRight() {}

  virtual void for_each_with(Entity &entity, UIComponent &component,
                             HasLeftRightListener &listener, float) {
    if (!component.was_rendered_to_screen)
      return;

    if (!context->has_focus(entity.id))
      return;

    if (direction_triggered(entity, InputAction::WidgetLeft)) {
      listener.cb(entity, -1);
    }
    if (direction_triggered(entity, InputAction::WidgetRight)) {
      listener.cb(entity, +1);
    }

    process_derived_children(entity, component);
  }

private:
  bool direction_triggered(const Entity &entity, InputAction action) {
    // Sliders and steppers step a value: pace held keys by time, not frames.
    if (entity.has_any<HasStepperState, HasSliderState>())
      return context->pressed_or_repeat(action);
    return context->pressed(action) || context->is_held_down(action);
  }

  void process_derived_children(Entity &parent, UIComponent &parent_component) {
    if (!parent.has<UIComponent>()) {
      return;
    }

    auto &ui_component = parent.get<UIComponent>();
    for (auto child_id : ui_component.children) {
      auto child_entity = UICollectionHolder::getEntityForID(child_id);
      if (!child_entity.has_value()) {
        continue;
      }

      Entity &child = child_entity.asE();
      if (!child.has<UIComponent>() || !child.has<ui::HasLeftRightListener>()) {
        continue;
      }

      auto &child_component = child.get<UIComponent>();
      auto &child_listener = child.get<ui::HasLeftRightListener>();

      if (!child_component.was_rendered_to_screen)
        continue;

      if (!context->has_focus(child.id))
        continue;

      if (direction_triggered(child, InputAction::WidgetLeft)) {
        child_listener.cb(child, -1);
      }
      if (direction_triggered(child, InputAction::WidgetRight)) {
        child_listener.cb(child, +1);
      }

      process_derived_children(child, child_component);
    }
  }
};

template <typename InputAction>
struct HandleSelectOnFocus
    : SystemWithUIContext<ui::SelectOnFocus, ui::HasClickListener> {
  UIContext<InputAction> *context;
  std::set<EntityID> last_focused_ids;

  virtual void once(float) override {
    this->context =
        EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    // this->include_derived_children = true;
  }

  virtual ~HandleSelectOnFocus() {}

  virtual void for_each_with(Entity &entity, UIComponent &component,
                             SelectOnFocus &selectOnFocus,
                             HasClickListener &hasClickListener, float) {
    if (!component.was_rendered_to_screen)
      return;

    // Check if this entity just gained focus
    bool currently_focused = context->has_focus(entity.id);
    bool was_focused = last_focused_ids.contains(entity.id);

    if (currently_focused && !was_focused &&
        context->focus_modality != FocusSource::Pointer) {
      hasClickListener.cb(entity);
      hasClickListener.down = true;
    }

    // Update our tracking
    if (currently_focused) {
      last_focused_ids.insert(entity.id);
    } else {
      last_focused_ids.erase(entity.id);
    }

    process_derived_children(entity, component);
  }

private:
  void process_derived_children(Entity &parent, UIComponent &parent_component) {
    if (!parent.has<UIComponent>()) {
      return;
    }

    auto &ui_component = parent.get<UIComponent>();
    for (auto child_id : ui_component.children) {
      auto child_entity = UICollectionHolder::getEntityForID(child_id);
      if (!child_entity.has_value()) {
        continue;
      }

      Entity &child = child_entity.asE();
      if (!child.has<UIComponent>() || !child.has<ui::SelectOnFocus>() ||
          !child.has<ui::HasClickListener>()) {
        continue;
      }

      auto &child_component = child.get<UIComponent>();
      auto &child_selectOnFocus = child.get<ui::SelectOnFocus>();
      auto &child_hasClickListener = child.get<ui::HasClickListener>();

      if (!child_component.was_rendered_to_screen)
        continue;

      // Check if this entity just gained focus
      bool currently_focused = context->has_focus(child.id);
      bool was_focused = last_focused_ids.contains(child.id);

      if (currently_focused && !was_focused &&
          context->focus_modality != FocusSource::Pointer) {
        child_hasClickListener.cb(child);
        child_hasClickListener.down = true;
      }

      // Update our tracking
      if (currently_focused) {
        last_focused_ids.insert(child.id);
      } else {
        last_focused_ids.erase(child.id);
      }

      process_derived_children(child, child_component);
    }
  }
};

template <typename InputAction>
struct UpdateDropdownOptions
    : SystemWithUIContext<HasDropdownState, HasChildrenComponent> {
  UIContext<InputAction> *context;

  virtual void once(float) override {
    this->context =
        EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
  }

  UpdateDropdownOptions()
      : SystemWithUIContext<HasDropdownState, HasChildrenComponent>() {}

  virtual void for_each_with(Entity &entity, UIComponent &component,
                             HasDropdownState &hasDropdownState,
                             HasChildrenComponent &hasChildren, float) {
      // The system should automatically filter entities to only those with
      // required components No need to manually check since
      // SystemWithUIContext<HasDropdownState, HasChildrenComponent> handles
      // this

      auto options = hasDropdownState.options;
  hasDropdownState.options = hasDropdownState.fetch_options(hasDropdownState);

  // Validate returned options
  // TODO replace with a pound define
  if (hasDropdownState.options.size() > 100) {
    log_error("UpdateDropdownOptions: Entity {} - fetch_options returned {} "
              "options - ABORTING",
              entity.id, hasDropdownState.options.size());
    return;
  }

  // detect if the options changed or if the state changed
  {
    bool changed = false;
    if (options.size() != hasDropdownState.options.size()) {
      changed = true;
    }

    // Validate the order and which strings have changed
    for (size_t i = 0; i < options.size(); ++i) {
      if (i >= hasDropdownState.options.size() ||
          options[i] != hasDropdownState.options[i]) {
        changed = true;
      }
    }

    // Check for new options
    if (hasDropdownState.options.size() > options.size()) {
      for (size_t i = options.size(); i < hasDropdownState.options.size();
           ++i) {
        changed = true;
      }
    }

    if (hasDropdownState.changed_since) {
      changed = true;
      hasDropdownState.changed_since = false;
    }

    if (!changed) {
      return;
    }
  }

  options = hasDropdownState.options;
  component.children.clear();

  if (hasChildren.children.size() == 0) {
    // no children and no options :)
    if (hasDropdownState.options.size() == 0) {
      log_warn("You have a dropdown with no options");
      return;
    }

    for (size_t i = 0; i < options.size(); i++) {
      Entity &child = UICollectionHolder::get().collection.createEntity();
      child.addComponent<UIComponentDebug>("dropdown_option");
      child.addComponent<UIComponent>(child.id)
          .set_desired_width(ui::Size{
              .dim = ui::Dim::Percent,
              .value = 1.f,
          })
          // The Size itself, not its number re-tagged as pixels.
          .set_desired_height(component.desired[Axis::Y])
          .set_parent(entity.id);
      child.addComponent<ui::HasLabel>(options[i], false);
      child.addComponent<ui::HasClickListener>([i, &entity](Entity &) {
        ui::HasDropdownState &hds = entity.get_with_child<HasDropdownState>();
        hds.changed_since = true;
        hds.on = !hds.on;

        hds.last_option_clicked = i;
        if (hds.on_option_changed)
          hds.on_option_changed(i);
      });
      hasChildren.add_child(child);
      // No mk() record for an option, so nothing else retires it.
      imm::link_ui_child(entity.id, child.id);
    }
  }
  // If we get here, we should have num_options children...

  if (!hasDropdownState.on) {
    // just draw the selected one...
    EntityID child_id =
        hasChildren.children[hasDropdownState.last_option_clicked];
    component.add_child(child_id);
  } else {
    for (EntityID child_id : hasChildren.children) {
      component.add_child(child_id);
    }
  }

  process_derived_children(entity, component, hasDropdownState, hasChildren);
}

private
    : void
      process_derived_children(Entity &parent, UIComponent &parent_component,
                               HasDropdownState &parent_hasDropdownState,
                               HasChildrenComponent &parent_hasChildren) {
  if (!parent.has<UIComponent>()) {
    return;
  }

  auto &ui_component = parent.get<UIComponent>();
  for (auto child_id : ui_component.children) {
    auto child_entity = UICollectionHolder::getEntityForID(child_id);
    if (!child_entity.has_value()) {
      continue;
    }

    Entity &child = child_entity.asE();
    if (!child.has<UIComponent>() || !child.has<HasDropdownState>() ||
        !child.has<HasChildrenComponent>()) {
      continue;
    }

    auto &child_component = child.get<UIComponent>();
    auto &child_hasDropdownState = child.get<HasDropdownState>();
    auto &child_hasChildren = child.get<HasChildrenComponent>();

    auto options = child_hasDropdownState.options;
    child_hasDropdownState.options =
        child_hasDropdownState.fetch_options(child_hasDropdownState);

    // Validate returned options
    if (child_hasDropdownState.options.size() > 100) {
      log_error("UpdateDropdownOptions: Entity {} - fetch_options returned {} "
                "options - ABORTING",
                child.id, child_hasDropdownState.options.size());
      continue;
    }

    // detect if the options changed or if the state changed
    {
      bool changed = false;
      if (options.size() != child_hasDropdownState.options.size()) {
        changed = true;
      }

      // Validate the order and which strings have changed
      for (size_t i = 0; i < options.size(); ++i) {
        if (i >= child_hasDropdownState.options.size() ||
            options[i] != child_hasDropdownState.options[i]) {
          changed = true;
        }
      }

      // Check for new options
      if (child_hasDropdownState.options.size() > options.size()) {
        for (size_t i = options.size();
             i < child_hasDropdownState.options.size(); ++i) {
          changed = true;
        }
      }

      if (child_hasDropdownState.changed_since) {
        changed = true;
        child_hasDropdownState.changed_since = false;
      }

      if (!changed) {
        continue;
      }
    }

    options = child_hasDropdownState.options;
    child_component.children.clear();

    if (child_hasChildren.children.size() == 0) {
      // no children and no options :)
      if (child_hasDropdownState.options.size() == 0) {
        log_warn("You have a dropdown with no options");
        continue;
      }

      for (size_t i = 0; i < options.size(); i++) {
        Entity &grandchild =
            UICollectionHolder::get().collection.createEntity();
        grandchild.addComponent<UIComponentDebug>("dropdown_option");
        grandchild.addComponent<UIComponent>(grandchild.id)
            .set_desired_width(ui::Size{
                .dim = ui::Dim::Percent,
                .value = 1.f,
            })
            .set_desired_height(child_component.desired[Axis::Y])
            .set_parent(child.id);
        grandchild.addComponent<ui::HasLabel>(options[i], false);
        grandchild.addComponent<ui::HasClickListener>([i, &child](Entity &) {
          ui::HasDropdownState &hds = child.get_with_child<HasDropdownState>();
          hds.changed_since = true;
          hds.on = !hds.on;

          hds.last_option_clicked = i;
          if (hds.on_option_changed)
            hds.on_option_changed(i);
        });
        child_hasChildren.add_child(grandchild);
        imm::link_ui_child(child.id, grandchild.id);
      }
    }
    // If we get here, we should have num_options children...

    if (!child_hasDropdownState.on) {
      // just draw the selected one...
      EntityID grandchild_id =
          child_hasChildren
              .children[child_hasDropdownState.last_option_clicked];
      child_component.add_child(grandchild_id);
    } else {
      for (EntityID grandchild_id : child_hasChildren.children) {
        child_component.add_child(grandchild_id);
      }
    }

    process_derived_children(child, child_component, child_hasDropdownState,
                             child_hasChildren);
  }
}
}; // namespace ui

/// Query the UI collection for the first entity carrying the given DragTag.
// TODO should we inline these?
inline OptEntity find_drag_tagged(DragTag tag) {
  auto &ui_coll = UICollectionHolder::get().collection;
  return EntityQuery(ui_coll, {.ignore_temp_warning = true})
      .whereHasTag(tag)
      // A cleaned-up overlay stays in the collection until the next merge,
      // and reusing it would put the new drag on an entity about to go.
      .whereLambda([](const Entity &e) { return !e.cleanup; })
      .gen_first();
}

/// Mark every entity carrying the given DragTag for cleanup.
inline void cleanup_drag_tagged(DragTag tag) {
  auto &ui_coll = UICollectionHolder::get().collection;
  EntityQuery(ui_coll, {.ignore_temp_warning = true})
      .whereHasTag(tag)
      .for_each_stream([](Entity &e) { e.cleanup = true; });
}

/// Clear the given DragTag from every entity that has it.
inline void untag_all(DragTag tag) {
  auto &ui_coll = UICollectionHolder::get().collection;
  EntityQuery(ui_coll, {.ignore_temp_warning = true})
      .whereHasTag(tag)
      .for_each_stream([tag](Entity &e) { e.disableTag(tag); });
}

/// Create or update the floating overlay entity at the given position.
/// On the first call, creates an overlay that renders the dragged subtree.
/// On subsequent calls, just updates the position of the existing overlay.
inline void create_or_update_drag_overlay(DragGroupState &state, float mouse_x,
                                          float mouse_y) {
  // If an overlay already exists, just reposition it.
  auto existing = find_drag_tagged(DragTag::Overlay);
  if (existing && existing.asE().has<UIComponent>()) {
    auto &cmp = existing.asE().get<UIComponent>();
    cmp.was_rendered_to_screen = true;
    cmp.computed_rel[Axis::X] = mouse_x - state.grab_offset_x;
    cmp.computed_rel[Axis::Y] = mouse_y - state.grab_offset_y;
    return;
  }

  // First frame of drag: create overlay from scratch.
  auto dragged_opt = find_drag_tagged(DragTag::DraggedItem);
  if (!dragged_opt)
    return;

  auto &ui_coll = UICollectionHolder::get().collection;
  Entity &overlay = ui_coll.createEntity();
  overlay.enableTag(DragTag::Overlay);
  overlay.addComponent<UIComponentDebug>("drag_overlay");
  auto &overlay_cmp = overlay.addComponent<UIComponent>(overlay.id);
  {
    overlay_cmp.absolute = true;
    overlay_cmp.render_layer = 1000;
    overlay_cmp.was_rendered_to_screen = true;

    // Position directly (layout already ran).
    overlay_cmp.computed[Axis::X] = state.dragged_width;
    overlay_cmp.computed[Axis::Y] = state.dragged_height;
    overlay_cmp.computed_rel[Axis::X] = mouse_x - state.grab_offset_x;
    overlay_cmp.computed_rel[Axis::Y] = mouse_y - state.grab_offset_y;
  }

  overlay.addComponent<HasDragPreview>(dragged_opt.asE().id);
}

/// Create or reuse a spacer entity sized to match the dragged item, then
/// insert it into the hover group's children list at the correct position.
/// The spacer entity is kept alive for the duration of the drag (same
/// pattern as the overlay) so it stays in the merged entity list and is
/// always discoverable via getEntityForID.
inline void create_or_update_drag_spacer(DragGroupState &state) {
  auto hover_opt = find_drag_tagged(DragTag::HoverGroup);
  if (!hover_opt || !hover_opt.asE().has<UIComponent>()) {
    // No hover (a refused drop): no gap anywhere. The children lists were rebuilt
    // this frame, so not inserting is enough, but hide the entity too so a
    // stale rect is never read as a landing place.
    if (auto stale = find_drag_tagged(DragTag::Spacer);
        stale && stale.asE().has<UIComponent>())
      stale.asE().get<UIComponent>().should_hide = true;
    return;
  }

  auto dragged_opt = find_drag_tagged(DragTag::DraggedItem);
  EntityID dragged_id = dragged_opt ? dragged_opt.asE().id : (EntityID)-1;

  auto &group_cmp = hover_opt.asE().get<UIComponent>();

  // The gap grows along the group's own axis when it opens in a group that
  // did not have one. Moving inside a group keeps it full size on purpose:
  // the siblings glide, which is the gap travelling, and a spacer that also
  // shrank would drag the child midpoints the hover index is read from.
  const bool row = group_cmp.flex_direction == FlexDirection::Row;
  const float progress = std::clamp(state.spacer_progress, 0.f, 1.f);
  const float spacer_w = state.dragged_width * (row ? progress : 1.f);
  const float spacer_h = state.dragged_height * (row ? 1.f : progress);

  // --- Reuse existing spacer or create a new one ---
  auto existing = find_drag_tagged(DragTag::Spacer);
  Entity *spacer_ptr = nullptr;
  if (existing && existing.asE().has<UIComponent>()) {
    spacer_ptr = &existing.asE();
    auto &spacer_cmp = spacer_ptr->get<UIComponent>();
    spacer_cmp.should_hide = false;
    spacer_cmp.set_parent(hover_opt.asE().id);
    spacer_cmp.set_desired_width(pixels(spacer_w));
    spacer_cmp.set_desired_height(pixels(spacer_h));
  } else {
    auto &ui_coll = UICollectionHolder::get().collection;
    Entity &spacer = ui_coll.createEntity();
    spacer.enableTag(DragTag::Spacer);
    spacer.addComponent<UIComponentDebug>("drag_spacer");
    auto &spacer_cmp = spacer.addComponent<UIComponent>(spacer.id);
    spacer_cmp.set_parent(hover_opt.asE().id);
    spacer_cmp.set_desired_width(pixels(spacer_w));
    spacer_cmp.set_desired_height(pixels(spacer_h));
    spacer_ptr = &spacer;
  }

  // Map hover_index (among visible children) to children list position,
  // skipping the hidden dragged entity.
  int target_pos = 0;
  int visible = 0;
  for (int i = 0; i < static_cast<int>(group_cmp.children.size()); i++) {
    if (group_cmp.children[i] == dragged_id) {
      target_pos++;
      continue;
    }
    if (visible == state.hover_index)
      break;
    visible++;
    target_pos++;
  }
  target_pos =
      std::min(target_pos, static_cast<int>(group_cmp.children.size()));
  group_cmp.children.insert(group_cmp.children.begin() + target_pos,
                            spacer_ptr->id);
}

// Reduced motion lands transforms, and a drag is all transform, so the
// composite is skipped whole rather than shortened. The drag itself still
// works: it is the old instant spacer and preview.
inline bool drag_motion_on(const DragGroupState &state) {
  return state.active_motion.has_value() && !motion::is_reduced() &&
         !motion::is_instant();
}

// One frame of an analytic spring, re-aimed at whatever the target is now.
// Carrying position and velocity across a re-aim is what keeps a sibling
// from snapping when the gap moves again while it is still travelling.
inline void drag_spring_step(float &x, float &v, float target,
                             motion::Spring spring, float dt) {
  if (dt <= 0.f)
    return;
  const auto out = motion::spring_solve(spring, {x, v, target}, dt);
  x = out.x;
  v = out.v;
}
inline float drag_motion_dt(float dt) {
  // The ceiling motion tracks use, so a hitch does not teleport a drag.
  return std::clamp(dt, 0.f, 0.1f);
}

// Pointer velocity over the last 100ms. One frame's delta is mostly polling
// jitter, and anything older than that is a throw the hand already took back.
inline Vector2Type drag_pointer_velocity(const DragGroupState &state) {
  if (state.pointer_samples.size() < 2)
    return {};
  const auto &last = state.pointer_samples.back();
  const DragGroupState::PointerSample *first = &state.pointer_samples.front();
  for (const auto &s : state.pointer_samples)
    if (last.t - s.t <= 0.1f) {
      first = &s;
      break;
    }
  const float span = last.t - first->t;
  if (span <= 0.001f)
    return {};
  Vector2Type v{(last.pos.x - first->pos.x) / span,
                (last.pos.y - first->pos.y) / span};
  const float speed = std::sqrt(v.x * v.x + v.y * v.y);
  if (speed > 2500.f) { // a flick across the screen is not a throw that far
    v.x *= 2500.f / speed;
    v.y *= 2500.f / speed;
  }
  return v;
}

template <typename InputAction> struct HandleDragGroupsPreLayout : System<> {
  bool should_iterate() const override { return false; }

  /// runs BEFORE RunAutoLayout.
  /// - Hides the dragged entity (should_hide) so layout skips it.
  /// - Inserts a spacer entity at the current hover position so the layout
  ///   reserves a gap.
  virtual ~HandleDragGroupsPreLayout() {}

  virtual void once(float dt) override {
    auto *state = EntityHelper::get_singleton_cmp<DragGroupState>();
    if (!state || !state->dragging)
      return;
    if (drag_motion_on(*state))
      drag_spring_step(state->spacer_progress, state->spacer_velocity, 1.f,
                       motion::Spring::smooth(), drag_motion_dt(dt));
    else
      state->spacer_progress = 1.f;

    // --- Hide the dragged entity ---
    auto dragged_opt = find_drag_tagged(DragTag::DraggedItem);
    if (!dragged_opt || !dragged_opt.asE().has<UIComponent>()) {
      cleanup_drag_tagged(DragTag::Spacer);
      cleanup_drag_tagged(DragTag::Overlay);
      untag_all(DragTag::DraggedItem);
      untag_all(DragTag::SourceGroup);
      untag_all(DragTag::HoverGroup);
      state->reset_drag();
      return;
    }
    dragged_opt.asE().get<UIComponent>().should_hide = true;

    // --- Reuse (or create) spacer and insert at hover position ---
    // The spacer entity is kept alive for the duration of the drag;
    // cleanup happens in clear_all_drag_tags when the drag ends.
    create_or_update_drag_spacer(*state);
  }
};

template <typename InputAction> struct HandleDragGroupsPostLayout : System<> {
  bool should_iterate() const override { return false; }

  /// runs AFTER RunAutoLayout and HandleDrags.
  /// - Detects drag start (mouse press inside a drag_group child).
  /// - While dragging: updates hover_group / hover_index, creates an overlay
  ///   entity at the mouse cursor (queued to render_cmds for this frame).
  /// - On mouse release: emits a DragGroupState::Event and cleans up.

  virtual ~HandleDragGroupsPostLayout() {}

  bool cancel_requested(UIContext<InputAction> &ctx) {
    if constexpr (magic_enum::enum_contains<InputAction>("MenuBack"))
      return ctx.pressed(InputAction::MenuBack);
    return false;
  }

  void cancel_drag(DragGroupState *state, UIContext<InputAction> *ctx = nullptr) {
    auto dragged_opt = find_drag_tagged(DragTag::DraggedItem);
    if (dragged_opt && dragged_opt.asE().has<UIComponent>())
      dragged_opt.asE().get<UIComponent>().should_hide = false;
    // Escape springs home like a refused drop, rather than vanishing.
    if (ctx && drag_motion_on(*state) && find_drag_tagged(DragTag::Overlay)) {
      begin_settle(state,
                   {ctx->mouse.pos.x - state->grab_offset_x,
                    ctx->mouse.pos.y - state->grab_offset_y},
                   {state->drag_source_rect.x, state->drag_source_rect.y});
      return;
    }
    clear_all_drag_tags(state);
  }

  void update_edge_scroll(UIContext<InputAction> &ctx, float dt) {
    if (dt <= 0.f)
      return;
    auto group_opt = find_drag_tagged(DragTag::HoverGroup);
    if (!group_opt)
      group_opt = find_drag_tagged(DragTag::SourceGroup);
    if (!group_opt || !group_opt.asE().has<UIComponent>())
      return;
    const bool horizontal =
        group_opt.asE().get<UIComponent>().flex_direction == FlexDirection::Row;

    EntityID view_id = -1;
    EntityID cur = group_opt.asE().id;
    for (int depth = 0; depth < 32 && cur != (EntityID)-1; depth++) {
      auto ent = ui::UICollectionHolder::getEntityForID(cur);
      if (!ent.has_value() || !ent.asE().has<UIComponent>())
        break;
      if (ent.asE().has<HasScrollView>()) {
        view_id = ent.asE().id;
        break;
      }
      cur = ent.asE().get<UIComponent>().parent;
    }
    if (view_id == (EntityID)-1)
      return;
    auto view_opt = ui::UICollectionHolder::getEntityForID(view_id);
    if (!view_opt.has_value())
      return;
    Entity &view = view_opt.asE();

    auto &scroll = view.get<HasScrollView>();
    const RectangleType rect =
        detail::apply_ancestor_transform(view, view.get<UIComponent>().rect());
    const float pos = horizontal ? ctx.mouse.pos.x : ctx.mouse.pos.y;
    const float near_edge = horizontal ? rect.x : rect.y;
    const float extent = horizontal ? rect.width : rect.height;
    if (extent <= 0.f)
      return;
    const float margin = DragGroupState::edge_scroll_margin_px;
    float delta = 0.f;
    if (pos < near_edge + margin)
      delta = -DragGroupState::edge_scroll_speed_px_s * dt *
              (1.f - std::max(0.f, pos - near_edge) / margin);
    else if (pos > near_edge + extent - margin)
      delta = DragGroupState::edge_scroll_speed_px_s * dt *
              (1.f - std::max(0.f, near_edge + extent - pos) / margin);
    if (delta == 0.f)
      return;
    if (horizontal) {
      scroll.scroll_offset.x += delta;
      scroll.scroll_target.x += delta;
    } else {
      scroll.scroll_offset.y += delta;
      scroll.scroll_target.y += delta;
    }
    scroll.clamp_scroll();
  }

  /// Remove all drag tags and clean up ephemeral entities.
  void clear_all_drag_tags(DragGroupState *state) {
    cleanup_drag_tagged(DragTag::Spacer);
    cleanup_drag_tagged(DragTag::Overlay);
    untag_all(DragTag::DraggedItem);
    untag_all(DragTag::SourceGroup);
    untag_all(DragTag::HoverGroup);
    state->reset_drag();
  }

  void finish_settle(DragGroupState *state) {
    if (auto item = ui::UICollectionHolder::getEntityForID(state->settle_item);
        item.has_value() && item.asE().has<HasOpacity>())
      item.asE().get<HasOpacity>().value = state->settle_item_opacity;
    cleanup_drag_tagged(DragTag::Overlay);
    state->settling = false;
    state->settle_fresh = false;
    state->settle_item = -1;
  }

  // Release, refusal and Escape all end here: the item goes back into layout
  // at once, so the list is honest, and the preview flies to wherever that
  // turned out to be. The target is read again every frame, which is what
  // lets the screen reorder, scroll or resize underneath the flight.
  void begin_settle(DragGroupState *state, Vector2Type from,
                    Vector2Type target) {
    auto dragged = find_drag_tagged(DragTag::DraggedItem);
    auto overlay = find_drag_tagged(DragTag::Overlay);
    if (!dragged || !overlay) {
      clear_all_drag_tags(state);
      return;
    }
    EntityID item = dragged.asE().id;
    float opacity = dragged.asE().has<HasOpacity>()
                        ? dragged.asE().get<HasOpacity>().value
                        : 1.f;
    Vector2Type velocity = drag_pointer_velocity(*state);
    if (dragged.asE().has<UIComponent>())
      dragged.asE().get<UIComponent>().should_hide = false;
    dragged.asE().addComponentIfMissing<HasOpacity>().value = 0.f;
    state->glides.erase(item);
    cleanup_drag_tagged(DragTag::Spacer);
    untag_all(DragTag::DraggedItem);
    untag_all(DragTag::SourceGroup);
    untag_all(DragTag::HoverGroup);
    state->reset_drag();
    state->settling = true;
    state->settle_fresh = true;
    state->settle_item = item;
    state->settle_pos = from;
    state->settle_velocity = velocity;
    state->settle_target = target;
    state->settle_item_opacity = opacity;
    if (overlay.asE().has<HasDragPreview>())
      overlay.asE().get<HasDragPreview>().source_opacity = opacity;
    if (overlay.asE().has<UIComponent>()) {
      auto &cmp = overlay.asE().get<UIComponent>();
      cmp.was_rendered_to_screen = true;
      cmp.computed_rel[Axis::X] = from.x;
      cmp.computed_rel[Axis::Y] = from.y;
    }
  }

  // Init resets modifiers on a rebuilt frame. On a frame nobody rebuilt, our
  // offset is still sitting there, so take exactly that back off.
  void undo_glide_offsets(DragGroupState *state) {
    for (auto &[id, glide] : state->glides) {
      if (!glide.has_applied)
        continue;
      glide.has_applied = false;
      auto opt = ui::UICollectionHolder::getEntityForID(id);
      if (!opt.has_value() || !opt.asE().has<HasUIModifiers>())
        continue;
      auto &mods = opt.asE().get<HasUIModifiers>();
      if (mods.translate_x == glide.expected.x &&
          mods.translate_y == glide.expected.y) {
        mods.translate_x -= glide.applied.x;
        mods.translate_y -= glide.applied.y;
      }
    }
  }

  void update_drag_motion(DragGroupState *state, UIContext<InputAction> *ctx,
                          float raw_dt) {
    if (!drag_motion_on(*state)) {
      if (state->settling)
        finish_settle(state);
      state->glides.clear();
      return;
    }
    if (!state->dragging && !state->settling && state->glides.empty())
      return;
    const float dt = drag_motion_dt(raw_dt);
    const DragMotion &motion = *state->active_motion;

    if (state->dragging) {
      auto hover = find_drag_tagged(DragTag::HoverGroup);
      if (!hover)
        state->spacer_group = -1;
      else if (hover.asE().id != state->spacer_group) {
        state->spacer_group = hover.asE().id;
        state->spacer_progress = 0.f;
        state->spacer_velocity = 0.f;
      }
      drag_spring_step(state->lift, state->lift_velocity, motion.lift_scale,
                       motion::Spring::snappy(), dt);
      // Lean into the movement, capped: a card thrown sideways tilts, one
      // placed carefully stays square.
      const float lean = std::clamp(drag_pointer_velocity(*state).x / 1200.f,
                                    -1.f, 1.f) *
                         motion.max_tilt_degrees;
      drag_spring_step(state->tilt, state->tilt_velocity, lean,
                       motion::Spring::snappy(), dt);
      if (auto overlay = find_drag_tagged(DragTag::Overlay);
          overlay && overlay.asE().has<HasDragPreview>()) {
        auto &preview = overlay.asE().get<HasDragPreview>();
        preview.scale = state->lift;
        preview.rotation = state->tilt;
        preview.shadow = motion.shadow;
        preview.source_opacity = -1.f;
      }
    }

    if (state->settling) {
      if (state->settle_fresh) {
        // Layout still has the item hidden this frame, so its rect means
        // nothing yet. Show the preview where the pointer left it.
        state->settle_fresh = false;
      } else {
        if (auto item = ui::UICollectionHolder::getEntityForID(state->settle_item);
            item.has_value() && item.asE().has<UIComponent>() &&
            !item.asE().get<UIComponent>().should_hide) {
          const RectangleType drawn = detail::apply_ancestor_transform(
              item.asE(), item.asE().get<UIComponent>().rect());
          state->settle_target = {drawn.x, drawn.y};
          if (item.asE().has<HasOpacity>() &&
              item.asE().get<HasOpacity>().value > 0.f)
            state->settle_item_opacity = item.asE().get<HasOpacity>().value;
        }
        drag_spring_step(state->settle_pos.x, state->settle_velocity.x,
                         state->settle_target.x, motion::Spring::smooth(), dt);
        drag_spring_step(state->settle_pos.y, state->settle_velocity.y,
                         state->settle_target.y, motion::Spring::smooth(), dt);
        drag_spring_step(state->lift, state->lift_velocity, 1.f,
                         motion::Spring::snappy(), dt);
        drag_spring_step(state->tilt, state->tilt_velocity, 0.f,
                         motion::Spring::snappy(), dt);
        const float dx = state->settle_target.x - state->settle_pos.x;
        const float dy = state->settle_target.y - state->settle_pos.y;
        const float speed = std::sqrt(state->settle_velocity.x * state->settle_velocity.x +
                                      state->settle_velocity.y * state->settle_velocity.y);
        if (dx * dx + dy * dy < 0.25f && speed < 20.f)
          finish_settle(state);
      }
      if (state->settling) {
        if (auto item = ui::UICollectionHolder::getEntityForID(state->settle_item);
            item.has_value())
          item.asE().addComponentIfMissing<HasOpacity>().value = 0.f;
        if (auto overlay = find_drag_tagged(DragTag::Overlay)) {
          if (overlay.asE().has<UIComponent>()) {
            auto &cmp = overlay.asE().get<UIComponent>();
            cmp.was_rendered_to_screen = true;
            cmp.computed_rel[Axis::X] = state->settle_pos.x;
            cmp.computed_rel[Axis::Y] = state->settle_pos.y;
          }
          if (overlay.asE().has<HasDragPreview>()) {
            auto &preview = overlay.asE().get<HasDragPreview>();
            preview.scale = state->lift;
            preview.rotation = state->tilt;
            preview.shadow = motion.shadow;
            preview.source_opacity = state->settle_item_opacity;
          }
          ctx->queue_render(RenderInfo{overlay.asE().id, 1000});
        } else {
          finish_settle(state);
        }
      }
    }

    // Siblings. This is drag-local FLIP: layout is the target every frame
    // and a modifier carries the difference, so children, clips and hit
    // tests all follow the painted card.
    EntityID excluded = state->settle_item;
    if (auto dragged = find_drag_tagged(DragTag::DraggedItem))
      excluded = dragged.asE().id;
    if (state->dragging || state->settling) {
      auto &ui_coll = UICollectionHolder::get().collection;
      auto groups = EntityQuery(ui_coll, {.ignore_temp_warning = true})
                        .whereHasTag(DragTag::Group)
                        .whereHasComponent<UIComponent>()
                        .gen();
      for (Entity &group : groups)
        for (EntityID id : group.get<UIComponent>().children) {
          if (id == excluded || state->glides.contains(id))
            continue;
          auto opt = ui::UICollectionHolder::getEntityForID(id);
          if (!opt.has_value() || !opt.asE().has<UIComponent>() ||
              opt.asE().hasTag(DragTag::Spacer) ||
              opt.asE().get<UIComponent>().should_hide)
            continue;
          const RectangleType r = opt.asE().get<UIComponent>().rect();
          state->glides[id] = DragGroupState::Glide{{r.x, r.y}, {}, {}, {}, false};
        }
    }
    bool all_home = true;
    for (auto it = state->glides.begin(); it != state->glides.end();) {
      auto opt = ui::UICollectionHolder::getEntityForID(it->first);
      if (!opt.has_value() || !opt.asE().has<UIComponent>() ||
          opt.asE().get<UIComponent>().should_hide || it->first == excluded) {
        it = state->glides.erase(it);
        continue;
      }
      const RectangleType r = opt.asE().get<UIComponent>().rect();
      auto &glide = it->second;
      drag_spring_step(glide.visual.x, glide.velocity.x, r.x,
                       motion::Spring::smooth(), dt);
      drag_spring_step(glide.visual.y, glide.velocity.y, r.y,
                       motion::Spring::smooth(), dt);
      Vector2Type offset{glide.visual.x - r.x, glide.visual.y - r.y};
      if (std::abs(offset.x) < 0.5f && std::abs(offset.y) < 0.5f &&
          std::abs(glide.velocity.x) < 10.f && std::abs(glide.velocity.y) < 10.f) {
        glide.visual = {r.x, r.y};
        glide.velocity = {};
        offset = {};
      } else {
        all_home = false;
      }
      if (offset.x != 0.f || offset.y != 0.f) {
        auto &mods = opt.asE().addComponentIfMissing<HasUIModifiers>();
        mods.translate_x += offset.x;
        mods.translate_y += offset.y;
        glide.applied = offset;
        glide.expected = {mods.translate_x, mods.translate_y};
        glide.has_applied = true;
      }
      ++it;
    }
    if (!state->dragging && !state->settling && all_home)
      state->glides.clear();
  }

  virtual void once(float dt) override {
    auto *state = EntityHelper::get_singleton_cmp<DragGroupState>();
    if (!state)
      return;
    auto *ctx = EntityHelper::get_singleton_cmp<UIContext<InputAction>>();
    if (!ctx)
      return;
    // The motion tail runs on every frame the pointer handler returns early
    // from, which is most of a settle.
    state->drag_clock += std::max(dt, 0.f);
    undo_glide_offsets(state);
    if (ctx->mouse.just_pressed) {
      state->pointer_samples.clear();
      if (state->settling)
        finish_settle(state); // a new press owns the screen now
    }
    if (ctx->mouse.left_down || state->dragging) {
      state->pointer_samples.push_back(
          {{ctx->mouse.pos.x, ctx->mouse.pos.y}, state->drag_clock});
      std::erase_if(state->pointer_samples, [&](const auto &s) {
        return state->drag_clock - s.t > 0.25f;
      });
    }
    handle_pointer(state, ctx, dt);
    update_drag_motion(state, ctx, dt);
  }

  void handle_pointer(DragGroupState *state, UIContext<InputAction> *ctx,
                      float dt) {
    if ((state->dragging || state->armed) && cancel_requested(*ctx)) {
      if (state->dragging)
        cancel_drag(state, ctx);
      else
        state->reset_drag();
      return;
    }

    auto &ui_coll = UICollectionHolder::get().collection;

    // Note: overlay is reused across frames (not recreated each frame)
    // because newly created entities aren't in the slot map until the next
    // merge, making them invisible to getEntityForID at render time.

    // --- Query all drag groups ---
    auto groups = EntityQuery(ui_coll, {.ignore_temp_warning = true})
                      .whereHasTag(DragTag::Group)
                      .whereHasComponent<UIComponent>()
                      .gen();

    // ---- Not dragging: arm on press, start on movement -------------------
    if (!state->dragging) {
      if (state->armed) {
        if (!ctx->mouse.left_down) {
          state->reset_drag(); // released without moving: it was a click
          return;
        }
        if (!ctx->mouse.press_moved)
          return;
        auto child_opt = ui::UICollectionHolder::getEntityForID(
            state->armed_item);
        auto group_opt = ui::UICollectionHolder::getEntityForID(
            state->armed_group);
        if (!child_opt.has_value() || !group_opt.has_value() ||
            !child_opt.asE().has<UIComponent>()) {
          state->reset_drag();
          return;
        }
        // Start now and fall through so the overlay appears this frame.
        state->dragging = true;
        state->armed = false;
        child_opt.asE().enableTag(DragTag::DraggedItem);
        group_opt.asE().enableTag(DragTag::SourceGroup);
        group_opt.asE().enableTag(DragTag::HoverGroup);
        child_opt.asE().get<UIComponent>().should_hide = true;
        state->lift = 1.f;
        state->lift_velocity = 0.f;
        state->tilt = 0.f;
        state->tilt_velocity = 0.f;
        state->spacer_progress = 1.f;
        state->spacer_velocity = 0.f;
        state->spacer_group = group_opt.asE().id;
        state->glides.erase(child_opt.asE().id);
      } else {
        if (!ctx->mouse.just_pressed)
          return;

        for (Entity &group : groups) {
          auto &group_cmp = group.get<UIComponent>();
          for (int i = 0; i < static_cast<int>(group_cmp.children.size());
               i++) {
            auto child_opt = EntityQuery(ui_coll, {.ignore_temp_warning = true})
                                 .whereID(group_cmp.children[i])
                                 .whereHasComponent<UIComponent>()
                                 .whereLambda([](const Entity &e) {
                                   return !e.get<UIComponent>().should_hide;
                                 })
                                 .gen_first();
            if (!child_opt)
              continue;

            Entity &child = child_opt.asE();
            auto &child_cmp = child.get<UIComponent>();
            const RectangleType drawn =
                detail::apply_ancestor_transform(child, child_cmp.rect());

            if (detail::point_in_hit_rect(child, child_cmp, ctx->mouse.pos)) {
              state->armed = true;
              state->armed_item = child.id;
              state->armed_group = group.id;
              state->drag_source_index = i;
              state->hover_index = i;
              state->dragged_width = drawn.width;
              state->dragged_height = drawn.height;
              state->grab_offset_x = ctx->mouse.pos.x - drawn.x;
              state->grab_offset_y = ctx->mouse.pos.y - drawn.y;
              state->drag_source_rect = drawn;
              state->active_motion = group.has<HasDragGroup>()
                                         ? group.get<HasDragGroup>().motion
                                         : std::nullopt;
              break;
            }
          }
          if (state->armed)
            break;
        }
        return;
      }
    }

    // ---- Mouse released: emit event and clean up ----------------------------
    if (!ctx->mouse.left_down) {
      auto source_opt = find_drag_tagged(DragTag::SourceGroup);
      auto hover_opt = find_drag_tagged(DragTag::HoverGroup);
      const RectangleType release_rect{ctx->mouse.pos.x - state->grab_offset_x,
                                       ctx->mouse.pos.y - state->grab_offset_y,
                                       state->dragged_width,
                                       state->dragged_height};
      // The gap layout reserved this frame is the landing place. Without a
      // spacer (released the frame the drag started) the item goes home.
      RectangleType target_rect = state->drag_source_rect;
      if (auto spacer = find_drag_tagged(DragTag::Spacer);
          spacer && spacer.asE().has<UIComponent>() &&
          !spacer.asE().get<UIComponent>().should_hide)
        target_rect = detail::apply_ancestor_transform(
            spacer.asE(), spacer.asE().get<UIComponent>().rect());

      if (source_opt && state->pointer_outside && !state->drop_blocked) {
        state->drag_outs.push_back(DragGroupState::Event{
            .source_group = source_opt.asE().id,
            .source_index = state->drag_source_index,
            .target_group = -1,
            .target_index = -1,
            .source_group_id = drag_group_id_of(source_opt.asE()),
            .source_rect = state->drag_source_rect,
            .release_rect = release_rect,
            .target_rect = state->drag_source_rect,
            .release_velocity = drag_pointer_velocity(*state),
        });
      } else if (source_opt && hover_opt && !state->drop_blocked) {
        EntityID source_id = source_opt.asE().id;
        EntityID hover_id = hover_opt.asE().id;
        if (hover_id != source_id ||
            state->hover_index != state->drag_source_index) {
          state->events.push_back(DragGroupState::Event{
              .source_group = source_id,
              .source_index = state->drag_source_index,
              .target_group = hover_id,
              .target_index = state->hover_index,
              .source_group_id = drag_group_id_of(source_opt.asE()),
              .target_group_id = drag_group_id_of(hover_opt.asE()),
              .source_rect = state->drag_source_rect,
              .release_rect = release_rect,
              .target_rect = target_rect,
              .release_velocity = drag_pointer_velocity(*state),
          });
        }
      }

      // Unhide dragged entity
      auto dragged_opt = find_drag_tagged(DragTag::DraggedItem);
      if (dragged_opt && dragged_opt.asE().has<UIComponent>()) {
        dragged_opt.asE().get<UIComponent>().should_hide = false;
      }

      // The preview flies into the gap, or home when the drop was refused.
      // A drag-out ends it here instead: what happens next is the screen's
      // (a floating panel, usually), and flying home would contradict it.
      if (drag_motion_on(*state) && !state->pointer_outside &&
          find_drag_tagged(DragTag::Overlay)) {
        const RectangleType landing =
            state->drop_blocked ? state->drag_source_rect : target_rect;
        begin_settle(state, {release_rect.x, release_rect.y},
                     {landing.x, landing.y});
        return;
      }
      clear_all_drag_tags(state);
      return;
    }

    // ---- Still dragging: update hover + create overlay ----------------------
    auto dragged_opt = find_drag_tagged(DragTag::DraggedItem);
    if (!dragged_opt) {
      clear_all_drag_tags(state);
      return;
    }

    EntityID dragged_id = dragged_opt.asE().id;

    // Default hover back to source group, when the source takes its own
    // item back. A pointer over a group that refuses it clears the hover
    // instead: that is the difference between "nowhere in particular" and
    // "not here", and only the first should keep a gap open at home.
    auto source_opt = find_drag_tagged(DragTag::SourceGroup);
    untag_all(DragTag::HoverGroup);
    state->drop_blocked = false;
    state->pointer_outside = true;
    if (source_opt && drag_group_accepts(source_opt.asE(), source_opt.asE())) {
      source_opt.asE().enableTag(DragTag::HoverGroup);
      state->hover_index = state->drag_source_index;
    }

    for (Entity &group : groups) {
      auto &group_cmp = group.get<UIComponent>();
      if (!detail::point_in_hit_rect(group, group_cmp, ctx->mouse.pos))
        continue;
      state->pointer_outside = false;
      if (!source_opt || !drag_group_accepts(source_opt.asE(), group)) {
        untag_all(DragTag::HoverGroup);
        state->drop_blocked = true;
        break;
      }

      // Move hover tag to this group
      untag_all(DragTag::HoverGroup);
      group.enableTag(DragTag::HoverGroup);

      // Determine insertion index among visible children.
      // Use the group's flex direction to pick the correct axis.
      bool horizontal = group_cmp.flex_direction == FlexDirection::Row;
      int insert_idx = 0;
      int visible_count = 0;
      for (int i = 0; i < static_cast<int>(group_cmp.children.size()); i++) {
        EntityID child_id = group_cmp.children[i];
        if (child_id == dragged_id)
          continue;

        auto child_opt = EntityQuery(ui_coll, {.ignore_temp_warning = true})
                             .whereID(child_id)
                             .whereHasComponent<UIComponent>()
                             .whereLambda([](const Entity &e) {
                               return !e.hasTag(DragTag::Spacer) &&
                                      !e.get<UIComponent>().should_hide;
                             })
                             .gen_first();
        if (!child_opt)
          continue;
        auto &child_cmp = child_opt.asE().template get<UIComponent>();
        auto r = detail::apply_ancestor_transform(child_opt.asE(), child_cmp.rect());
        float child_mid =
            horizontal ? (r.x + r.width / 2.0f) : (r.y + r.height / 2.0f);
        float mouse_pos = horizontal ? ctx->mouse.pos.x : ctx->mouse.pos.y;
        if (mouse_pos > child_mid) {
          insert_idx = visible_count + 1;
        }
        visible_count++;
      }

      state->hover_index = insert_idx;
      break;
    }

    update_edge_scroll(*ctx, dt);

    // --- Create or update floating overlay at cursor ---
    create_or_update_drag_overlay(*state, ctx->mouse.pos.x, ctx->mouse.pos.y);

    // Queue for rendering at a high layer.
    auto overlay_opt = find_drag_tagged(DragTag::Overlay);
    if (overlay_opt) {
      ctx->queue_render(RenderInfo{overlay_opt.asE().id, 1000});
    }
  }
};

/// Processes mouse wheel input for all entities with HasScrollView.
/// Runs after RunAutoLayout so that entity rects reflect the current frame.
/// Replaces the inline wheel handling that was previously in scroll_view().
// Dragging the scrollbar thumb.
//
// The bar is drawn, not an entity, so it cannot go through the normal hit-test.
// This runs before HandleClicks and swallows the press when it lands on a bar,
// otherwise grabbing the thumb would also click whatever row is behind it.
template <typename InputAction>
struct HandleScrollbarDrag : SystemWithUIContext<HasScrollView> {
  UIContext<InputAction> *context = nullptr;

  virtual void once(float) override {
    this->context = EntityHelper::get_singleton_cmp<UIContext<InputAction>>();
  }

  static bool inside(const RectangleType &r, float x, float y) {
    return x >= r.x && x <= r.x + r.width && y >= r.y && y <= r.y + r.height;
  }

  virtual void for_each_with(Entity &entity, UIComponent &cmp,
                             HasScrollView &scroll, float) override {
    if (!context)
      return;
    if (!cmp.was_rendered_to_screen || cmp.should_hide ||
        entity.has<ShouldHide>() ||
        context->pointer_is_owned_externally() ||
        !context->is_input_allowed(entity.id)) {
      scroll.dragging_scrollbar = false;
      return;
    }

    // Same rect the bar is drawn against, so grabbing it where you see it works
    // even inside another scroll view.
    const RectangleType view = detail::apply_ancestor_transform(entity, cmp.rect());

    const ScrollbarMetrics m = scrollbar_metrics(
        scroll, cmp.resolved_scaling_mode, context->screen_height,
        context->theme.ui_scale, context->screen_width);
    const Vector2Type pointer = detail::pointer_in_entity_space(
        entity, {context->mouse.pos.x, context->mouse.pos.y});
    const float mx = pointer.x, my = pointer.y;

    // Turn a thumb position back into a scroll offset. The inverse of what
    // scrollbar_geometry does, so the thumb lands under the cursor.
    const auto apply = [&](bool vertical, float near_edge) {
      const ScrollbarGeometry g =
          scrollbar_geometry(scroll, view, vertical, m.thickness, m.min_thumb);
      if (!g.visible)
        return;
      const float extent = vertical ? view.height : view.width;
      const float len = vertical ? g.thumb.height : g.thumb.width;
      const float travel = extent - len;
      const float content = vertical ? scroll.content_size.y : scroll.content_size.x;
      const float max_scroll = std::max(0.f, content - extent);
      if (travel <= 0.f || max_scroll <= 0.f)
        return;
      const float origin = vertical ? view.y : view.x;
      const float pos = std::clamp(near_edge - origin, 0.f, travel);
      const float value = (pos / travel) * max_scroll;
      // Both, explicitly. ease_scroll spots a direct write by comparing
      // scroll_offset against last_eased_offset -- but clamp_scroll below
      // resyncs those two, so relying on that signal would let the easing pull
      // the thumb straight back to a target still sitting where the drag
      // started. A drag is authoritative: say so on both fields.
      if (vertical) {
        scroll.scroll_offset.y = value;
        scroll.scroll_target.y = value;
      } else {
        scroll.scroll_offset.x = value;
        scroll.scroll_target.x = value;
      }
      scroll.clamp_scroll();
    };

    if (scroll.dragging_scrollbar) {
      if (!context->mouse.left_down) {
        scroll.dragging_scrollbar = false;
        return;
      }
      apply(scroll.drag_is_vertical,
            (scroll.drag_is_vertical ? my : mx) - scroll.drag_grab_offset);
      // Keep swallowing while held, or the release lands on the content.
      context->set_hot(context->ROOT);
      context->set_active(context->ROOT);
      return;
    }

    if (!context->mouse.just_pressed)
      return;

    const auto try_grab = [&](bool vertical) -> bool {
      const ScrollbarGeometry g =
          scrollbar_geometry(scroll, view, vertical, m.thickness, m.min_thumb);
      if (!g.visible || !inside(g.track, mx, my))
        return false;

      const float len = vertical ? g.thumb.height : g.thumb.width;
      if (inside(g.thumb, mx, my)) {
        // Grab where it was clicked, so the thumb does not jump under the
        // cursor on the first pixel of movement.
        scroll.drag_grab_offset =
            (vertical ? my - g.thumb.y : mx - g.thumb.x);
      } else {
        // Clicking the track jumps there, centred, and keeps the drag.
        scroll.drag_grab_offset = len / 2.f;
      }
      scroll.dragging_scrollbar = true;
      scroll.drag_is_vertical = vertical;
      apply(vertical, (vertical ? my : mx) - scroll.drag_grab_offset);
      context->set_hot(context->ROOT);
      context->set_active(context->ROOT);
      return true;
    };

    if (scroll.vertical_enabled && try_grab(true))
      return;
    if (scroll.horizontal_enabled)
      (void)try_grab(false);
  }
};

/// Keeps scroll views that share a HasScrollView::sync_group together.
///
/// Runs after HandleScrollInput, so the member the wheel moved is already
/// authoritative and everyone else is brought to it. Both the target and the
/// eased offset are copied: matching only targets would leave the followers a
/// frame behind, and once the offsets agree they stay in lockstep on their own
/// because each view eases the same distance every frame.
/// Keeps views sharing a HasScrollView::sync_group at the same offset.
// Applies in after(): EntityQuery cannot see UI entities from once().
struct SyncScrollViews : System<HasScrollView> {
  struct Position {
    Vector2Type target;
    Vector2Type offset;
  };

  std::map<size_t, Position> drivers;
  std::vector<std::reference_wrapper<HasScrollView>> members;

  virtual void once(float) override {
    drivers.clear();
    members.clear();
  }

  virtual void for_each_with(Entity &, HasScrollView &sv, float) override {
    if (sv.sync_group == 0)
      return;
    members.push_back(sv);

    // Unchanged since we wrote it: a follower.
    if (sv.scroll_target.x == sv.last_synced.x &&
        sv.scroll_target.y == sv.last_synced.y)
      return;
    drivers[sv.sync_group] = Position{sv.scroll_target, sv.scroll_offset};
  }

  virtual void after(float) override {
    if (drivers.empty())
      return;

    for (HasScrollView &sv : members) {
      const auto it = drivers.find(sv.sync_group);
      if (it == drivers.end())
        continue;

      if (sv.vertical_enabled) {
        sv.scroll_target.y = it->second.target.y;
        sv.scroll_offset.y = it->second.offset.y;
      }
      if (sv.horizontal_enabled) {
        sv.scroll_target.x = it->second.target.x;
        sv.scroll_offset.x = it->second.offset.x;
      }
      sv.clamp_scroll();
      // Post-clamp, or a clamped view reads as a driver.
      sv.last_synced = sv.scroll_target;
    }
  }
};

template <typename InputAction>
struct HandleScrollInput : SystemWithUIContext<HasScrollView> {
  UIContext<InputAction> *context;

  virtual ~HandleScrollInput() {}

  virtual void once(float) override {
    this->context = EntityHelper::get_singleton_cmp<UIContext<InputAction>>();
  }

  virtual void for_each_with(Entity &entity, UIComponent &cmp,
                             HasScrollView &scroll_state, float dt) {
    // TODO can we make this a tag?
    if (!cmp.was_rendered_to_screen)
      return;
    // TODO can we combine these?
    if (cmp.should_hide || entity.has<ShouldHide>())
      return;

    // Update viewport size from computed layout
    scroll_state.viewport_size = {cmp.computed[Axis::X], cmp.computed[Axis::Y]};

    // Ease the rendered offset toward the target EVERY frame (before any early
    // return), so an in-progress smooth-scroll glide keeps animating even when
    // the cursor leaves the view. No-op (snaps) when scroll_smoothing >= 1.
    scroll_state.ease_scroll(dt);

    // In auto mode, skip scroll input when content fits in viewport
    if (scroll_state.auto_overflow) {
      bool needs_v =
          scroll_state.vertical_enabled && scroll_state.needs_scroll_y();
      bool needs_h =
          scroll_state.horizontal_enabled && scroll_state.needs_scroll_x();
      if (!needs_v && !needs_h) {
        scroll_state.scroll_offset = {0, 0};
        scroll_state.scroll_target = {0, 0};
        return;
      }
    }

    // Skip input on the first frame when rect hasn't been computed yet
    RectangleType rect = cmp.rect();
    if (rect.width <= 0.0f || rect.height <= 0.0f)
      return;

    if (!context || context->pointer_is_owned_externally() ||
        !context->is_input_allowed(entity.id))
      return;

    if (!detail::point_in_hit_rect(entity, cmp, context->mouse.pos))
      return;

    Vector2Type wheel_v = input::get_mouse_wheel_move_v();
    const float wheel_speed =
        input::get_mouse_wheel_kind() == WheelDeltaKind::Precise
            ? scroll_state.scroll_speed_precise
            : scroll_state.scroll_speed;
    if (wheel_v.x == 0.f &&
        (input::get_current_modifiers() & input::KeyChord::MOD_SHIFT))
      wheel_v = {wheel_v.y, 0.f};

    // TODO add support for customizing this for "natural" scroll
    // Direction multiplier: natural scrolling (default) vs inverted
    float direction = scroll_state.invert_scroll ? 1.0f : -1.0f;

    // Wheel writes to scroll_target; scroll_offset eases toward it (above).
    // Vertical scrolling
    if (scroll_state.vertical_enabled && wheel_v.y != 0.0f) {
      scroll_state.scroll_target.y +=
          direction * wheel_v.y * wheel_speed;
    }

    // Horizontal scrolling
    if (scroll_state.horizontal_enabled && wheel_v.x != 0.0f) {
      scroll_state.scroll_target.x +=
          direction * wheel_v.x * wheel_speed;
    }

    scroll_state.clamp_scroll();
  }
};

} // namespace afterhours

} // namespace afterhours
