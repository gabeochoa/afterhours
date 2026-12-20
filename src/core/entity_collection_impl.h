#pragma once

// The collection's work: rebuilding membership lists and secondary
// indexes, the slot table, pooling and creating entities, merging the
// temp list, cleanup and retirement, level-scope destruction, session
// reset, and rebuilding the handle store after a wholesale replace. In the
// order the header had them, so the library object at -O2 still sees its
// own helpers above each caller.

#include "entity_collection.h"

#include <algorithm>

namespace afterhours {

AH_DEF void EntityCollection::ensure_indexes_fresh() const {
  if (indexes_are_fresh())
    return;
  for (auto &[_, idx] : indexes)
    idx->clear();
  ++stats().index_rebuilds;
  for (const auto &sp : entities_DO_NOT_USE) {
    if (!sp || sp->cleanup)
      continue;
    const EntityHandle h = handle_for(*sp);
    if (h.is_invalid())
      continue;
    for (auto &[_, idx] : indexes)
      idx->consider(*sp, h);
  }
  indexed_version = version;
}

AH_DEF void EntityCollection::ensure_membership_fresh(ComponentID id) const {
  if (id >= max_num_components)
    return;
  if (membership_lists_.size() != max_num_components) {
    membership_lists_.assign(max_num_components, Entities{});
    membership_stamps_.assign(max_num_components, MembershipStamp{});
  }
  if (membership_is_fresh(id))
    return;
  Entities &list = membership_lists_[id];
  list.clear();
  ++stats().membership_rebuilds;
  for (const auto &sp : entities_DO_NOT_USE) {
    if (sp && sp->componentSet.test(id))
      list.push_back(sp);
  }
  membership_stamps_[id] = {version,
                            COMPONENT_MUTATION_GEN.load(
                                std::memory_order_relaxed),
                            component_mutation_gen(id),
                            entities_DO_NOT_USE.size()};
}

AH_DEF const Entities &EntityCollection::membership_for(ComponentID id) const {
  static const Entities none;
  if (id >= max_num_components)
    return none;
  ensure_membership_fresh(id);
  if (id >= membership_lists_.size())
    return none;
  return membership_lists_[id];
}

AH_DEF Entities EntityCollection::membership_candidates(
    const std::vector<ComponentID> &ids) const {
  Entities out;
  if (ids.empty())
    return out;
  for (const ComponentID id : ids) {
    if (id >= max_num_components)
      return out;
    ensure_membership_fresh(id);
  }
  const Entities *smallest = nullptr;
  for (const ComponentID id : ids) {
    if (id >= membership_lists_.size())
      return out;
    const Entities &list = membership_lists_[id];
    if (!smallest || list.size() < smallest->size())
      smallest = &list;
  }
  out.reserve(smallest->size());
  for (const auto &sp : *smallest) {
    bool has_all = true;
    for (const ComponentID id : ids) {
      if (!sp->componentSet.test(id)) {
        has_all = false;
        break;
      }
    }
    if (has_all)
      out.push_back(sp);
  }
  stats().membership_candidates += out.size();
  return out;
}

AH_DEF void EntityCollection::reserve_entities(size_t count) {
  max_pool_size_ = std::max(max_pool_size_, count * 2);
  entity_pool_.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    entity_pool_.push_back(std::make_shared<Entity>(EntityID{-1}));
  }
}

AH_DEF std::size_t EntityCollection::free_id_count() {
  std::lock_guard<std::mutex> lock(detail::free_entity_ids_mutex());
  return detail::free_entity_ids().size();
}

AH_DEF EntityHandle::Slot EntityCollection::alloc_slot_index() {
  if (!free_slots.empty()) {
    const EntityHandle::Slot slot = free_slots.back();
    free_slots.pop_back();
    return slot;
  }
  slots.push_back(Slot{});
  return static_cast<EntityHandle::Slot>(slots.size() - 1);
}

AH_DEF void EntityCollection::ensure_id_mapping_size(const EntityID id) {
  if (id < 0)
    return;
  const auto need = static_cast<std::size_t>(id) + 1;
  if (id_to_slot.size() < need) {
    id_to_slot.resize(need, EntityHandle::INVALID_SLOT);
  }
}

AH_DEF void EntityCollection::assign_slot_to_entity(const EntityType &sp) {
  if (!sp || slot_for(*sp) != EntityHandle::INVALID_SLOT)
    return;
  if (!sp->ah_owner_collection)
    sp->ah_owner_collection = this;

  const EntityHandle::Slot slot = alloc_slot_index();
  if (slot >= slots.size()) {
    log_error("alloc_slot_index returned out-of-range slot {}", slot);
    return;
  }
  slots[slot].ent = sp;
  if (sp->ah_owner_collection == this)
    sp->ah_slot_index = slot;
  // An entity entered the slot table, so any index built before now is short
  // one row. Bumping here rather than at each caller means a path added later
  // cannot forget to.
  ++version;

  ensure_id_mapping_size(sp->id);
  if (sp->id >= 0)
    id_to_slot[static_cast<std::size_t>(sp->id)] = slot;
}

AH_DEF void EntityCollection::invalidate_entity_slot_if_any(
    const EntityType &sp) {
  if (!sp)
    return;
  for (size_t c = sp->componentSet.next_set(0); c < max_num_components;
       c = sp->componentSet.next_set(c + 1))
    note_component_mutation(c);
  const EntityID id = sp->id;
  const EntityHandle::Slot slot = slot_for(*sp);
  if (sp->ah_owner_collection == this)
    sp->ah_slot_index = EntityHandle::INVALID_SLOT;

  if (id >= 0 && static_cast<std::size_t>(id) < id_to_slot.size()) {
    if (id_to_slot[static_cast<std::size_t>(id)] == slot) {
      id_to_slot[static_cast<std::size_t>(id)] = EntityHandle::INVALID_SLOT;
    }
  }

  if (slot == EntityHandle::INVALID_SLOT)
    return;
  if (slot >= slots.size()) {
    log_error("invalidate_entity_slot_if_any: out-of-range slot {}", slot);
    return;
  }

  Slot &s = slots[slot];
  if (s.ent) {
    s.ent.reset();
  }
  s.gen = bump_gen(s.gen);
  free_slots.push_back(slot);
  // An entity left, so an index built before now holds a row that resolves
  // to nothing. The same reason as assign_slot_to_entity above.
  ++version;
}

AH_DEF void EntityCollection::activate_level_scope(LevelScopeId id) {
  if (id == NO_LEVEL_SCOPE)
    return;
  deactivate_level_scope(id);
  level_scope_stack_.push_back(id);
}

AH_DEF void EntityCollection::deactivate_level_scope(LevelScopeId id) {
  std::erase(level_scope_stack_, id);
}

AH_DEF std::size_t
EntityCollection::count_level_scope_entities(LevelScopeId id) const {
  if (id == NO_LEVEL_SCOPE)
    return 0;
  std::size_t count = 0;
  for (const Entities *list : {&entities_DO_NOT_USE, &temp_entities}) {
    for (const auto &sp : *list) {
      if (sp && sp->level_scope_id == id && !permanent_ids.contains(sp->id))
        ++count;
    }
  }
  return count;
}

AH_DEF Entity &EntityCollection::createEntityWithOptions(
    const CreationOptions &options) {
  if (temp_entities.capacity() == 0) [[unlikely]]
    reserve_temp_space();

  EntityType e;
  if (!entity_pool_.empty()) {
    e = std::move(entity_pool_.back());
    entity_pool_.pop_back();
    e->recycle(alloc_entity_id());
  } else {
    e = std::make_shared<Entity>(alloc_entity_id());
  }
  e->ah_owner_collection = this;
  // Permanent entities are app-owned by definition -- settings and the
  // other app singletons must survive every level switch, including one
  // whose load happened to create them -- so they never take a stamp.
  e->level_scope_id =
      options.is_permanent ? NO_LEVEL_SCOPE : current_level_scope_id();
  temp_entities.push_back(e);
  // Identity does not wait for the merge: handle_for works immediately, so a
  // caller building an entity and its children needs no mid-frame merge.
  assign_slot_to_entity(e);

  if (options.is_permanent) {
    permanent_ids.insert(e->id);
  }

  return *e;
}

AH_DEF void EntityCollection::merge_entity_arrays() {
  if (temp_entities.empty())
    return;
  ++version;

  for (const auto &entity : temp_entities) {
    if (!entity)
      continue;
    if (entity->cleanup) {
      // Dropped here rather than reaching cleanup()'s sweep, so this is the
      // only place its slot and singleton registrations can be released.
      for (auto it = singletonMap.begin(); it != singletonMap.end();)
        it = it->second == entity.get() ? singletonMap.erase(it) : ++it;
      invalidate_entity_slot_if_any(entity);
      if (owns(*entity))
        detail::free_entity_id(entity->id);
      continue;
    }
    entities_DO_NOT_USE.push_back(entity);
    assign_slot_to_entity(entity);
  }
  temp_entities.clear();
}

AH_DEF void EntityCollection::markIDForCleanup(const int e_id) {
  if (e_id < 0)
    return;
  // Fast path: use the id_to_slot mapping for O(1) lookup.
  const auto idx = static_cast<std::size_t>(e_id);
  if (idx < id_to_slot.size()) {
    const auto slot = id_to_slot[idx];
    if (slot != EntityHandle::INVALID_SLOT && slot < slots.size()) {
      if (auto &sp = slots[slot].ent; sp && sp->id == e_id) {
        sp->cleanup = true;
        return;
      }
    }
  }
  // Fallback: linear scan (handles edge cases where id_to_slot is stale).
  for (const auto &sp : get_entities()) {
    if (sp && sp->id == e_id) {
      sp->cleanup = true;
      return;
    }
  }
}

AH_DEF std::unordered_set<Entity *> EntityCollection::singleton_entity_set() const {
  std::unordered_set<Entity *> singleton_entities;
  singleton_entities.reserve(singletonMap.size());
  for (const auto &[_, ptr] : singletonMap) {
    singleton_entities.insert(ptr);
  }
  return singleton_entities;
}

AH_DEF void EntityCollection::retire_removed_entity(
    EntityType removed,
    std::unordered_set<Entity *> &singleton_entities,
    bool destroy_components) {
  if (!removed)
    return;
  // Remove any singleton registrations pointing at this entity,
  // but only if this entity is actually a singleton.
  if (singleton_entities.count(removed.get())) {
    Entity *removed_ptr = removed.get();
    for (auto it = singletonMap.begin(); it != singletonMap.end();) {
      if (it->second == removed_ptr) {
        it = singletonMap.erase(it);
      } else {
        ++it;
      }
    }
    singleton_entities.erase(removed_ptr);
  }
  // An alias collection only drops its reference. Destroying components,
  // pooling, or freeing the ID could recycle an entity its owner has live.
  const bool owned = owns(*removed);
  if (destroy_components && owned) {
    removed->clear_components();
    removed->tags.reset();
    removed->level_scope_id = NO_LEVEL_SCOPE;
  }
  invalidate_entity_slot_if_any(removed);
  if (owned) {
    detail::free_entity_id(removed->id);
    if (entity_pool_.size() < max_pool_size_)
      entity_pool_.push_back(std::move(removed));
  }
}

AH_DEF std::size_t EntityCollection::destroy_level_scope_from(
    Entities &entities, LevelScopeId id,
    std::unordered_set<Entity *> &singleton_entities) {
  // Detach the list before any component destructor runs. A destructor
  // that creates an entity appends to temp_entities, and compacting
  // that same vector in place would either lose the new entity or
  // iterate through a reallocation. Survivors go back in their
  // original relative order, which UI tab order depends on.
  Entities old = std::move(entities);
  entities.clear();
  entities.reserve(old.size());
  std::size_t destroyed = 0;
  for (auto &sp : old) {
    if (!sp || sp->level_scope_id != id) {
      entities.push_back(std::move(sp));
      continue;
    }
    if (permanent_ids.contains(sp->id)) {
      // Made permanent after the load created it -- the UI root takes
      // exactly this path -- so it's app-owned now. Detach it from the
      // dead load instead of destroying it.
      sp->level_scope_id = NO_LEVEL_SCOPE;
      entities.push_back(std::move(sp));
      continue;
    }
    retire_removed_entity(std::move(sp), singleton_entities,
                          /*destroy_components=*/true);
    ++destroyed;
  }
  return destroyed;
}

AH_DEF void EntityCollection::cleanup() {
  merge_entity_arrays();
  Entities &entities = get_entities_for_mod();
  std::unordered_set<Entity *> singleton_entities = singleton_entity_set();

  // Stable compaction: survivors keep their relative order. Read cursor
  // scans, write cursor packs, and the tail is dropped once at the end.
  std::size_t write = 0;
  for (std::size_t read = 0; read < entities.size(); ++read) {
    const auto &sp = entities[read];
    if (sp && !sp->cleanup) {
      if (write != read)
        entities[write] = std::move(entities[read]);
      ++write;
      continue;
    }
    retire_removed_entity(std::move(entities[read]), singleton_entities,
                          /*destroy_components=*/false);
  }
  entities.resize(write);
}

AH_DEF std::size_t EntityCollection::destroy_level_scope_entities(
    LevelScopeId id) {
  if (id == NO_LEVEL_SCOPE)
    return 0;
  std::unordered_set<Entity *> singleton_entities = singleton_entity_set();
  // Pending entities are the newest ones, so they go first.
  return destroy_level_scope_from(temp_entities, id, singleton_entities) +
         destroy_level_scope_from(entities_DO_NOT_USE, id,
                                  singleton_entities);
}

AH_DEF void EntityCollection::delete_all_entities_NO_REALLY_I_MEAN_ALL() {
  Entities &entities = get_entities_for_mod();

  // Invalidate slots for all entities we currently know about.
  for (auto &sp : entities) {
    invalidate_entity_slot_if_any(sp);
  }
  for (auto &sp : temp_entities) {
    invalidate_entity_slot_if_any(sp);
  }

  entities.clear();
  temp_entities.clear();
  permanent_ids.clear();
  singletonMap.clear();
  // Deleting everything ends every level with it, whether this came
  // from shutdown() or a session reset. A scope left on the stack
  // would stamp whatever the next session creates with a dead load.
  level_scope_stack_.clear();
}

AH_DEF void EntityCollection::reset_for_new_session() {
  delete_all_entities_NO_REALLY_I_MEAN_ALL();
  slots.clear();
  free_slots.clear();
  id_to_slot.clear();
  detail::clear_free_entity_ids();
  entity_pool_.clear();
  for (auto &[_, idx] : indexes)
    idx->clear();
  indexed_version = static_cast<std::size_t>(-1);
  ++version;
  ENTITY_ID_GEN.store(0);
  ++session_generation_;
}

AH_DEF void EntityCollection::delete_all_entities(const bool include_permanent) {
  merge_entity_arrays();

  if (include_permanent) {
    delete_all_entities_NO_REALLY_I_MEAN_ALL();
    return;
  }

  Entities &entities = get_entities_for_mod();

  // Build singleton membership set for fast skip.
  std::unordered_set<Entity *> singleton_entities;
  singleton_entities.reserve(singletonMap.size());
  for (const auto &[_, ptr] : singletonMap) {
    singleton_entities.insert(ptr);
  }

  std::size_t i = 0;
  while (i < entities.size()) {
    const auto &sp = entities[i];
    const bool keep = sp && permanent_ids.contains(sp->id);
    if (keep) {
      ++i;
      continue;
    }

    // Remove singleton registrations only if this entity is a singleton.
    if (sp && singleton_entities.count(sp.get())) {
      Entity *removed = sp.get();
      for (auto it = singletonMap.begin(); it != singletonMap.end();) {
        if (it->second == removed) {
          it = singletonMap.erase(it);
        } else {
          ++it;
        }
      }
      singleton_entities.erase(removed);
    }

    // Invalidate slot/id mapping so lookups and handles don't retain
    // references to removed entities.
    invalidate_entity_slot_if_any(entities[i]);

    if (i != entities.size() - 1)
      std::swap(entities[i], entities.back());
    entities.pop_back();
  }
}

AH_DEF void EntityCollection::rebuild_handle_store_from_entities() {
  // Every handle recorded anywhere is about to mean something else, and
  // clearing to an empty entity list would otherwise bump nothing.
  ++version;
  slots.clear();
  free_slots.clear();
  id_to_slot.clear();

  // Ensure owned entities don't think they already have a slot. An alias
  // keeps whatever slot its owner gave it.
  for (auto &sp : entities_DO_NOT_USE) {
    if (sp && sp->ah_owner_collection == this)
      sp->ah_slot_index = EntityHandle::INVALID_SLOT;
  }

  for (auto &sp : entities_DO_NOT_USE) {
    if (!sp)
      continue;
    if (sp->cleanup)
      continue;
    for (size_t c = sp->componentSet.next_set(0); c < max_num_components;
         c = sp->componentSet.next_set(c + 1))
      note_component_mutation(c);
    assign_slot_to_entity(sp);
  }
}

AH_DEF void EntityCollection::replace_all_entities(Entities new_entities) {
  // Clear all runtime-only state.
  entities_DO_NOT_USE.clear();
  temp_entities.clear();
  permanent_ids.clear();
  singletonMap.clear();
  level_scope_stack_.clear();

  // Replace and rebuild indices.
  entities_DO_NOT_USE = std::move(new_entities);
  rebuild_handle_store_from_entities();
}

AH_DEF std::shared_ptr<Entity> EntityCollection::getEntityAsSharedPtr(
    const Entity &entity) const {
  const EntityID id = entity.id;
  if (id >= 0) {
    const std::size_t idx = static_cast<std::size_t>(id);
    if (idx < id_to_slot.size()) {
      const EntityHandle::Slot slot = id_to_slot[idx];
      if (slot != EntityHandle::INVALID_SLOT && slot < slots.size()) {
        if (const auto &sp = slots[slot].ent; sp && sp->id == id)
          return sp;
      }
    }
  }
  for (const std::shared_ptr<Entity> &current_entity : get_entities()) {
    if (entity.id == current_entity->id)
      return current_entity;
  }
  return {};
}

} // namespace afterhours
