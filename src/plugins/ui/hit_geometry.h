#pragma once


#include <utility>

#include "../../ecs.h"
#include "../../rect.h"
#include "components.h"
#include "context.h"
#include "ui_collection.h"
#include "ui_core_components.h"

namespace afterhours {

namespace ui {

namespace detail {
static inline RectangleType intersect_rects(const RectangleType &a,
                                            const RectangleType &b) {
  return rect::intersection(a, b);
}

// {false,{}} if no clip ancestor.
static inline std::pair<bool, RectangleType>
compute_intersected_clip_rect(const Entity &entity, bool include_self = true) {
  if (!entity.has<UIComponent>())
    return {false, {}};

  EntityID pid = entity.get<UIComponent>().parent;
  bool found = false;
  RectangleType result = {};

  // Hidden clips own label; focus ring passes include_self=false.
  if (include_self && entity.has<HasClipChildren>() &&
      !entity.has<HasScrollView>()) {
    result = entity.get<UIComponent>().rect();
    if (entity.has<HasUIModifiers>())
      result = entity.get<HasUIModifiers>().apply_modifier(result);
    result = apply_ancestor_transform(entity, result);
    found = true;
  }

  int guard = 0;
  while (pid >= 0 && guard < 64) {
    OptEntity opt_parent = UICollectionHolder::getEntityForID(pid);
    if (!opt_parent.valid())
      break;
    Entity &parent = opt_parent.asE();

    if (parent.has_any<HasScrollView, HasClipChildren>()) {
      if (parent.has<HasScrollView>()) {
        const HasScrollView &sv = parent.get<HasScrollView>();
        if (sv.auto_overflow && !sv.needs_scroll_y() &&
            !sv.needs_scroll_x()) {
          if (!parent.has<UIComponent>())
            break;
          pid = parent.get<UIComponent>().parent;
          ++guard;
          continue;
        }
      }

      RectangleType ancestor_rect = parent.get<UIComponent>().rect();
      if (parent.has<HasUIModifiers>())
        ancestor_rect = parent.get<HasUIModifiers>().apply_modifier(ancestor_rect);
      ancestor_rect = apply_ancestor_transform(parent, ancestor_rect);
      if (!found) {
        result = ancestor_rect;
        found = true;
      } else {
        result = intersect_rects(result, ancestor_rect);
      }
    }

    if (!parent.has<UIComponent>())
      break;
    pid = parent.get<UIComponent>().parent;
    ++guard;
  }
  return {found, result};
}

static inline RectangleType clip_hit_rect(const Entity &entity,
                                          RectangleType rect) {
  auto [has_clip, clip] = compute_intersected_clip_rect(entity);
  return has_clip ? intersect_rects(rect, clip) : rect;
}

// Translation, scroll, clip: one hit rect.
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

// Ancestor, not self.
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

static inline RectangleType hit_rect(const Entity &entity,
                                     const UIComponent &component) {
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
                                     const input::MousePosition &pos) {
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
  const WorldTransform world = resolve_world_transform(entity, rect);
  rect = world.rect;
  auto [has_clip, clip] = compute_intersected_clip_rect(entity);
  if (has_clip && !is_mouse_inside(pos, clip))
    return false;
  if (world.rotation == 0.f)
    return is_mouse_inside(pos, rect);
  HasUIModifiers rotated;
  rotated.rotation = world.rotation;
  rotated.origin_x = 0.5f;
  rotated.origin_y = 0.5f;
  return rotated.contains_rotated(rect, pos.x, pos.y);
}

}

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

  for (EntityID child_id : cmp.children) {
    if (is_point_inside_entity_tree(child_id, pos))
      return true;
  }

  return false;
}

}

}
