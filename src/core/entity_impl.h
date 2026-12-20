#pragma once

// The process-wide id free list and the Entity bodies that are not an
// accessor. The constructors and destructor are here for what they imply
// rather than what they say: a component array of AFTER_HOURS_MAX_COMPONENTS
// unique_ptrs to build and tear down, which every unit that made an Entity
// was generating. ~Entity is the key function, so the vtable is emitted
// once too. The free list's mutex and vector were function-local statics in
// inline functions and still are; in compiled mode there is one of each by
// construction instead of one vague-linkage copy for the linker to fold,
// which matters more here than most places, because two free lists would
// hand the same id out twice.

#include "entity.h"

namespace afterhours {

namespace detail {

AH_DEF std::mutex &free_entity_ids_mutex() {
  static std::mutex m;
  return m;
}

AH_DEF std::vector<EntityID> &free_entity_ids() {
  static std::vector<EntityID> ids;
  return ids;
}

AH_DEF EntityID alloc_entity_id() {
  std::lock_guard<std::mutex> lock(free_entity_ids_mutex());
  auto &ids = free_entity_ids();
  if (!ids.empty()) {
    const EntityID id = ids.back();
    ids.pop_back();
    return id;
  }
  return ENTITY_ID_GEN++;
}

AH_DEF void free_entity_id(EntityID id) {
  if (id < 0)
    return;
  std::lock_guard<std::mutex> lock(free_entity_ids_mutex());
  free_entity_ids().push_back(id);
}

AH_DEF void clear_free_entity_ids() {
  std::lock_guard<std::mutex> lock(free_entity_ids_mutex());
  free_entity_ids().clear();
}

} // namespace detail

AH_DEF Entity::Entity() : id(ENTITY_ID_GEN++) {}

AH_DEF Entity::Entity(EntityID id_) : id(id_) {}

AH_DEF Entity::Entity(Entity &&other) noexcept = default;

AH_DEF Entity::~Entity() {}

AH_DEF void Entity::clear_components() {
  for (size_t i = componentSet.next_set(0); i < max_num_components;
       i = componentSet.next_set(i + 1)) {
    note_component_mutation(i);
    componentArray[i].reset();
  }
  componentSet.reset();
}

AH_DEF void Entity::recycle(EntityID new_id) {
  clear_components();
  tags.reset();
  cleanup = false;
  level_scope_id = NO_LEVEL_SCOPE;
  entity_type = 0;
  user_data = 0;
  ah_slot_index = EntityHandle::INVALID_SLOT;
  ah_owner_collection = nullptr;
  id = new_id;
}

} // namespace afterhours
