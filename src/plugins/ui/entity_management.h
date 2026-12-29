#pragma once

#include <algorithm>
#include <cassert>
#include <map>
#include <source_location>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../../ecs.h"
#include "../../logging.h"
#include "../../warn_once.h"
#include "ui_collection.h"

namespace afterhours {

namespace ui {

namespace imm {

using UI_UUID = size_t;

struct UIElementRecord {
  EntityID id;
  size_t last_built_frame;
  // Which item a recycled row is currently showing. 0 means not recycled.
  size_t key = 0;
  // The parent the element was created under (the parent need not have a
  // record itself -- a raw root entity is a fine parent). -1 when a record
  // was made by hand, outside mk().
  EntityID parent_id = -1;
  // Identity, not just the ID. IDs are reused, so a stale record that only
  // remembers one can retire whatever fresh entity inherited it.
  std::weak_ptr<Entity> entity;
};

inline EntityType live_ui_entity(const std::weak_ptr<Entity> &weak,
                                 EntityID id) {
  EntityType sp = weak.lock();
  return sp && sp->id == id ? sp : EntityType{};
}
inline std::map<UI_UUID, UIElementRecord> existing_ui_elements;
inline std::unordered_map<EntityID, size_t> ui_element_keys;

inline std::optional<size_t> ui_element_key(EntityID id) {
  auto it = ui_element_keys.find(id);
  return it == ui_element_keys.end() ? std::nullopt
                                     : std::optional<size_t>(it->second);
}

// Parent -> children, linked once when a child is created and unlinked when
// the child is retired. This is the persistent counterpart to
// UIComponent::children, which is cleared and rebuilt every frame and so is
// empty for exactly the widgets retirement needs it for: ones nothing has
// built lately. Retiring a parent walks this map down, never the entity
// array up.
struct UIChildLink {
  EntityID id;
  std::weak_ptr<Entity> entity;
};
inline std::unordered_map<EntityID, std::vector<UIChildLink>>
    ui_element_children;

inline void unlink_ui_child(EntityID parent_id, EntityID child_id) {
  auto it = ui_element_children.find(parent_id);
  if (it == ui_element_children.end())
    return;
  auto &kids = it->second;
  kids.erase(std::remove_if(kids.begin(), kids.end(),
                             [child_id](const UIChildLink &link) {
                               return link.id == child_id;
                             }),
             kids.end());
  if (kids.empty())
    ui_element_children.erase(it);
}

// Record that child_id was created under parent_id, so retiring the parent
// retires the child with it. An entity created outside mk() (a dropdown's
// options, say) has no record to expire, so its creator calls this itself;
// moving a child is unlink from the old parent, then link to the new one.
inline void link_ui_child(EntityID parent_id, EntityID child_id) {
  if (parent_id < 0 || child_id < 0 || parent_id == child_id)
    return;
  OptEntity child = UICollectionHolder::getEntityForID(child_id);
  if (!child.valid())
    return;
  EntityType sp =
      UICollectionHolder::get().collection.shared_ptr_for(child.asE());
  if (!sp)
    sp = EntityHelper::get_default_collection().shared_ptr_for(child.asE());
  if (!sp)
    return;
  auto &kids = ui_element_children[parent_id];
  if (std::find_if(kids.begin(), kids.end(), [&](const UIChildLink &link) {
        return live_ui_entity(link.entity, link.id) == sp;
      }) == kids.end())
    kids.push_back({child_id, sp});
}

// Bumped once per frame by retire_unbuilt_ui_elements().
inline size_t ui_build_frame = 0;

// Frames a widget may go unbuilt before it is destroyed. 0 disables the sweep,
// for an app that holds EntityIDs across screens and does its own lifetime.
inline size_t ui_retire_grace_frames = 90;

using EntityParent = std::pair<RefEntity, RefEntity>;

inline std::pair<Entity &, Entity &> deref(EntityParent p) {
  return {p.first.get(), p.second.get()};
}

inline EntityParent
mk(Entity &parent, EntityID otherID = -1,
   const std::source_location location = std::source_location::current());

// Instance scoping for repeated imm subtrees (mk_instance/ImmScope).
//
// BUILD ASSUMPTION: every imm registry in this header --
// existing_ui_elements, ui_element_keys, ui_element_children,
// ui_build_frame, and imm_instance_stack below -- is process-global, not
// per-UIContext. Build one UIContext at a time, on one thread: finish a
// context's frame (closing every ImmScope) before building the next.
// A scope salts whatever context is built while it is open, so a scope held
// across two contexts salts both; interleaved or concurrent builds from two
// contexts are unsupported. Sequential contexts are fine:
// clear_existing_ui_elements() resets the registries between them, and an
// ImmScope always unwinds on scope exit, even by exception.
// Active instance keys, outermost first; mixed into every mk hash below.
inline std::vector<EntityID> imm_instance_stack;

struct ImmScope {
  explicit ImmScope(EntityID instance_key) {
    imm_instance_stack.push_back(instance_key);
  }
  ~ImmScope() {
    // An unbalanced close would pop an empty stack, which is UB on vector.
    // Fail loudly instead; the empty check also covers NDEBUG builds.
    assert(!imm_instance_stack.empty() &&
           "ImmScope closed with an empty instance stack");
    if (!imm_instance_stack.empty())
      imm_instance_stack.pop_back();
  }
  ImmScope(const ImmScope &) = delete;
  ImmScope &operator=(const ImmScope &) = delete;
};

inline EntityParent
mk_instance(Entity &parent, EntityID instance_key,
            const std::source_location location =
                std::source_location::current());

// A recycled list row reuses one entity for a position in the visible window
// rather than creating one per item. `otherID` is that position and `key` is
// the item currently in it, so *key_changed_out reports the position has moved
// to a different item and whatever the old one was doing has to be undone.
inline EntityParent
mk_keyed(Entity &parent, EntityID otherID, size_t key,
         bool *key_changed_out = nullptr,
         const std::source_location location = std::source_location::current());

// The same bytes the old stringstream spelled out, hashed in place. mk() runs
// once per widget per frame, and building a stringstream and materialising the
// string it holds cost about five allocations and 1.5 KB every single time,
// for a question that is pure lookup once the widget exists.
inline UI_UUID hash_call_site(EntityID parent_id, EntityID otherID,
                              const std::source_location &loc) {
  UI_UUID h = 1469598103934665603ull; // FNV-1a offset basis
  const auto mix = [&h](unsigned char c) {
    h ^= c;
    h *= 1099511628211ull;
  };
  const auto mix_int = [&mix](long long v) {
    for (int i = 0; i < 8; i++)
      mix(static_cast<unsigned char>((v >> (i * 8)) & 0xff));
  };
  // The characters, not the pointer: the same call site in a header gets a
  // different literal address per translation unit, and must still hash alike.
  const auto mix_str = [&mix](const char *s) {
    if (!s)
      return;
    while (*s)
      mix(static_cast<unsigned char>(*s++));
  };
  mix_int(parent_id);
  mix_int(otherID);
  mix_int(static_cast<long long>(imm_instance_stack.size()));
  for (EntityID k : imm_instance_stack)
    mix_int(k);
  mix_str(loc.file_name());
  mix_int(loc.line());
  mix_int(loc.column());
  mix_str(loc.function_name());
  return h;
}

// Shared by mk() and mk_keyed(): resolve the call site to its entity, stamp it
// built, and report whether the slot changed item.
inline EntityParent mk_impl(Entity &parent, EntityID otherID, size_t key,
                            bool has_key, bool *key_changed_out,
                            const std::source_location &location);
inline EntityParent mk_impl_hash(Entity &parent, UI_UUID hash, size_t key,
                                 bool has_key, bool *key_changed_out,
                                 const std::source_location &location) {
  if (key_changed_out)
    *key_changed_out = false;

  if (auto found = existing_ui_elements.find(hash);
      found != existing_ui_elements.end()) {
    auto &record = found->second;
    if (EntityType sp = live_ui_entity(record.entity, record.id)) {
      if (record.last_built_frame == ui_build_frame) {
        // Collision only, so steady state pays one comparison.
        warn_once(hash,
                  "mk() collision at {}:{}: this record was already built "
                  "this frame, so the second widget overwrites the first. "
                  "Pass a distinct id or key, or scope the subtree.",
                  location.file_name(), location.line());
      }
      record.last_built_frame = ui_build_frame;
      if (has_key) {
        if (key_changed_out && record.key != key)
          *key_changed_out = true;
        record.key = key;
        ui_element_keys[record.id] = key;
      }
      if (record.parent_id != parent.id) {
        // mk_item() moved it. Retirement should follow the new parent, or
        // retiring the old list would take a card that now lives elsewhere.
        unlink_ui_child(record.parent_id, record.id);
        record.parent_id = parent.id;
        link_ui_child(parent.id, record.id);
      }
      log_trace("Reusing element {} for {}", hash, record.id);
      return {*sp, parent};
    }
    // The widget was destroyed outside retirement, and its ID may already
    // belong to someone else. Drop the record and build a fresh widget.
    ui_element_keys.erase(record.id);
    existing_ui_elements.erase(found);
  }

  Entity &entity = UICollectionHolder::get().collection.createEntity();
  existing_ui_elements[hash] = {
      entity.id, ui_build_frame, has_key ? key : 0, parent.id,
      UICollectionHolder::get().collection.shared_ptr_for(entity)};
  if (has_key)
    ui_element_keys[entity.id] = key;
  link_ui_child(parent.id, entity.id);
  // A slot seen for the first time has not changed item; it has no history.
  log_trace("Creating element {} for {}", hash, entity.id);
  return {entity, parent};
}

inline EntityParent mk_impl(Entity &parent, EntityID otherID, size_t key,
                            bool has_key, bool *key_changed_out,
                            const std::source_location &location) {
  return mk_impl_hash(parent, hash_call_site(parent.id, otherID, location),
                      key, has_key, key_changed_out, location);
}

inline EntityParent
mk(Entity &parent, EntityID otherID,
   const std::source_location location) {
  return mk_impl(parent, otherID, 0, false, nullptr, location);
}

// An element that belongs to an item rather than a place in the tree. mk()
// hashes the parent in, so a card dropped into another list came back as a
// different entity: the drag preview pointed at a subtree nobody built any
// more and painted a blank card next to the real one. mk_item() hashes the
// call site and the item key only, and re-links retirement when the parent
// changes. Keys need to be unique at that call site, and stable for the item.
inline EntityParent
mk_item(Entity &parent, std::string_view item_key,
        const std::source_location location = std::source_location::current()) {
  UI_UUID hash = hash_call_site(-777, -777, location);
  for (char c : item_key) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 1099511628211ull;
  }
  return mk_impl_hash(parent, hash, std::hash<std::string_view>{}(item_key),
                      true, nullptr, location);
}

inline EntityParent mk_instance(Entity &parent, EntityID instance_key,
                                const std::source_location location) {
  ImmScope scope(instance_key);
  return mk_impl(parent, -1, 0, false, nullptr, location);
}

inline EntityParent mk_keyed(Entity &parent, EntityID otherID, size_t key,
                             bool *key_changed_out,
                             const std::source_location location) {
  return mk_impl(parent, otherID, key, true, key_changed_out, location);
}

// Mark for destruction; the collection's own cleanup() does the freeing.
inline bool mark_ui_element_for_cleanup(const UIElementRecord &record) {
  EntityType sp = live_ui_entity(record.entity, record.id);
  if (!sp)
    return false;
  sp->cleanup = true;
  return true;
}

// Mark every creation-linked descendant of the ids in `dying` (which it
// grows as it goes), erasing the record of any descendant that has one. A
// descendant with no record -- a raw entity linked by its creator -- is
// marked too: nothing else would ever retire it.
inline void cascade_cleanup_to_linked_children(std::vector<EntityID> &dying) {
  std::unordered_map<EntityID, UI_UUID> record_by_id;
  for (const auto &[hash, record] : existing_ui_elements)
    record_by_id[record.id] = hash;
  std::unordered_set<EntityID> seen(dying.begin(), dying.end());
  for (size_t i = 0; i < dying.size(); i++) {
    auto it = ui_element_children.find(dying[i]);
    if (it == ui_element_children.end())
      continue;
    std::vector<UIChildLink> kids = std::move(it->second);
    ui_element_children.erase(it);
    for (const UIChildLink &link : kids) {
      EntityType sp = live_ui_entity(link.entity, link.id);
      if (!sp || !seen.insert(link.id).second)
        continue;
      sp->cleanup = true;
      if (auto rit = record_by_id.find(link.id); rit != record_by_id.end()) {
        existing_ui_elements.erase(rit->second);
        record_by_id.erase(rit);
      }
      ui_element_keys.erase(link.id);
      dying.push_back(link.id);
    }
  }
}

inline void clear_existing_ui_elements() {
  std::vector<EntityID> dying;
  for (const auto &[hash, record] : existing_ui_elements) {
    if (mark_ui_element_for_cleanup(record))
      dying.push_back(record.id);
  }
  cascade_cleanup_to_linked_children(dying);
  existing_ui_elements.clear();
  ui_element_keys.clear();
  ui_element_children.clear();
}

// Destroy widgets nothing has built for ui_retire_grace_frames. Retaining an
// entity per call site with nothing to retire one is not a cache, it is a leak
// with a bounded key space: every system then walks the union of every screen
// the app has ever shown.
//
// A widget that expires takes its creation-linked subtree with it in the
// same sweep: children stop being built because their parent stopped, not
// on their own schedule, and a child still inside its own grace window is
// an orphan, not a survivor.
inline void retire_unbuilt_ui_elements() {
  if (ui_retire_grace_frames > 0) {
    std::vector<EntityID> dying;
    for (auto it = existing_ui_elements.begin();
         it != existing_ui_elements.end();) {
      if (ui_build_frame - it->second.last_built_frame <=
          ui_retire_grace_frames) {
        ++it;
        continue;
      }
      // Unlink before the record goes: a stale link would let a later
      // retirement of this parent cascade onto whatever entity reuses
      // this id.
      unlink_ui_child(it->second.parent_id, it->second.id);
      if (mark_ui_element_for_cleanup(it->second))
        dying.push_back(it->second.id);
      ui_element_keys.erase(it->second.id);
      it = existing_ui_elements.erase(it);
    }
    if (!dying.empty())
      cascade_cleanup_to_linked_children(dying);
  }
  ui_build_frame++;
}

} // namespace imm

} // namespace ui

} // namespace afterhours
