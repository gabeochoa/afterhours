#pragma once

// Helpers above callers for -O2.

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
  // Bump here: later paths can't forget.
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
  // Permanent entities never take a stamp.
  e->level_scope_id =
      options.is_permanent ? NO_LEVEL_SCOPE : current_level_scope_id();
  temp_entities.push_back(e);
  // handle_for works before merge.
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
      // Only place slot/singletons released.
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
  // Fallback if id_to_slot stale.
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
  // Alias drops reference only.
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
  // Detach before destructors; order kept.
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
      // Made permanent: detach, don't destroy.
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

  // Stable compaction: relative order.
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
  // Pending newest: first.
  return destroy_level_scope_from(temp_entities, id, singleton_entities) +
         destroy_level_scope_from(entities_DO_NOT_USE, id,
                                  singleton_entities);
}

AH_DEF void EntityCollection::delete_all_entities_NO_REALLY_I_MEAN_ALL() {
  Entities &entities = get_entities_for_mod();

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
  // Dead scope would stamp next session.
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

    invalidate_entity_slot_if_any(entities[i]);

    if (i != entities.size() - 1)
      std::swap(entities[i], entities.back());
    entities.pop_back();
  }
}

AH_DEF void EntityCollection::rebuild_handle_store_from_entities() {
  // Empty list would otherwise bump nothing.
  ++version;
  slots.clear();
  free_slots.clear();
  id_to_slot.clear();

  // Alias keeps owner's slot.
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
  entities_DO_NOT_USE.clear();
  temp_entities.clear();
  permanent_ids.clear();
  singletonMap.clear();
  level_scope_stack_.clear();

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

}
