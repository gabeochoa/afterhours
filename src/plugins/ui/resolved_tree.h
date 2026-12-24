#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "ui_collection.h"
#include "ui_core_components.h"

namespace afterhours {
namespace ui {

// Tree last clear took apart, from children lists layout walked
// (parent fields lie for reused/dormant widgets). Read with rects
// before new layout.

namespace detail {

// Epoch per clear: dormant child keeps old parent otherwise.
inline std::uint64_t &resolved_tree_epoch() {
  static std::uint64_t epoch = 0;
  return epoch;
}

inline void begin_resolved_tree_snapshot() {
  if (++resolved_tree_epoch() == 0)
    ++resolved_tree_epoch();
}

// Handles, not reused ids. O(1) per edge, capacity kept, always on
// (probe added later still needs that frame).
inline void snapshot_and_clear_children(Entity &entity, UIComponent &cmp) {
  const std::uint64_t epoch = resolved_tree_epoch();
  auto &snapshot = cmp.resolved_tree_;
  snapshot.children.clear();
  snapshot.children.reserve(cmp.children.size());
  snapshot.children_epoch = epoch;
  const EntityHandle self = UICollectionHolder::handle_for(entity);
  for (EntityID child_id : cmp.children) {
    OptEntity child = UICollectionHolder::getEntityForID(child_id);
    if (!child.valid() || child.asE().cleanup ||
        !child.asE().has<UIComponent>())
      continue;
    const EntityHandle handle = UICollectionHolder::handle_for(child.asE());
    if (!handle.is_valid())
      continue;
    snapshot.children.push_back(handle);
    // Two parents: both list it, last wins parent.
    auto &child_snapshot = child.asE().get<UIComponent>().resolved_tree_;
    child_snapshot.parent = self;
    child_snapshot.parent_epoch = epoch;
  }
  cmp.children.clear();
}

inline bool live_ui_entity(const Entity &entity) {
  return !entity.cleanup && entity.has<UIComponent>();
}

} // namespace detail

// Layout order; retired children dropped.
inline std::vector<EntityID> resolved_children(EntityID id) {
  std::vector<EntityID> out;
  OptEntity entity = UICollectionHolder::getEntityForID(id);
  if (!entity.valid() || !detail::live_ui_entity(entity.asE()))
    return out;
  const auto &snapshot = entity.asE().get<UIComponent>().resolved_tree_;
  if (snapshot.children_epoch != detail::resolved_tree_epoch())
    return out;
  out.reserve(snapshot.children.size());
  for (EntityHandle handle : snapshot.children) {
    OptEntity child = UICollectionHolder::resolve(handle);
    if (child.valid() && detail::live_ui_entity(child.asE()))
      out.push_back(child.asE().id);
  }
  return out;
}

inline std::optional<EntityID> resolved_parent(EntityID id) {
  OptEntity entity = UICollectionHolder::getEntityForID(id);
  if (!entity.valid() || !detail::live_ui_entity(entity.asE()))
    return std::nullopt;
  const auto &snapshot = entity.asE().get<UIComponent>().resolved_tree_;
  if (snapshot.parent_epoch != detail::resolved_tree_epoch())
    return std::nullopt;
  OptEntity parent = UICollectionHolder::resolve(snapshot.parent);
  if (!parent.valid() || !detail::live_ui_entity(parent.asE()))
    return std::nullopt;
  return parent.asE().id;
}

} // namespace ui
} // namespace afterhours
