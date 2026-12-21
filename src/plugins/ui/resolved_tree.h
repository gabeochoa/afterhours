#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "ui_collection.h"
#include "ui_core_components.h"

namespace afterhours {
namespace ui {

// The tree the last clear pass took apart, readable while the next one is
// being built.
//
// Rects have always survived the frame boundary and the structure hasn't:
// ClearUIComponentChildren empties every `children` list so the immediate
// pass can re-parent from scratch, and app code only runs after that. So a
// probe could print a parent's real rect and then find nothing inside it,
// which is how a 2px disagreement between a turn and its meta row ended up
// being settled by diffing two screenshots.
//
// The snapshot is taken in that clear pass, from the `children` lists
// layout actually walked. Deriving it from `parent` instead would be
// wrong twice over: a reused widget keeps the parent it was created
// under, and a dormant one keeps a parent it no longer has.

namespace detail {

// One epoch per clear pass. A child nobody built last frame isn't in any
// `children` list, so nothing overwrites its old parent; the epoch is what
// tells the accessor that parent belongs to an older tree.
inline std::uint64_t &resolved_tree_epoch() {
  static std::uint64_t epoch = 0;
  return epoch;
}

inline void begin_resolved_tree_snapshot() {
  if (++resolved_tree_epoch() == 0)
    ++resolved_tree_epoch();
}

// Keep this component's edges, then clear them the way the pass always has.
//
// Handles, not ids. Ids are reused, so a snapshot of ids would hand back
// whatever fresh widget inherited a retired child's id and call it the
// child. A handle's generation bumps when its slot is invalidated, so it
// resolves to nothing instead. The price is one O(1) slot lookup per edge
// per frame, in a pass that already visits every UIComponent; the vectors
// keep their capacity, so a steady tree allocates nothing, and only a
// reader allocates the ids it asked for. It isn't free when nobody reads
// it, and an opt-in flag would mean the probe you add after seeing the bug
// still has no tree for the frame that showed it.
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
    // A child listed under two parents is a bug in the tree, not something
    // to arbitrate here: both lists keep it, and the last parent the pass
    // reaches is the one resolved_parent names.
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

// The children `id` had in the tree the last clear pass took apart, in the
// order layout walked them. Empty for a leaf, for an element that wasn't
// built that frame, and for an id that isn't a live UI element. Children
// retired since the snapshot are dropped rather than flagged: their rects
// are the point of the walk, and a dead entity has none worth reading.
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

// The parent `id` had in that same tree, or nothing for a root, for an
// element that wasn't built that frame, and for one whose parent has been
// retired since.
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
