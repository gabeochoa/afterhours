#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <unordered_set>
#include <vector>

#include "../debug_allocator.h"
#include "../logging.h"
#include "../type_name.h"
#include "base_component.h"
#include "entity.h"
#include "entity_handle.h"

namespace afterhours {

// Type aliases - these match the ones in entity_helper.h
// Defined here to avoid circular dependency
using EntityType = std::shared_ptr<Entity>;

#ifdef AFTER_HOURS_ENTITY_ALLOC_DEBUG
using EntityAllocator = developer::DebugAllocator<EntityType>;
#else
using EntityAllocator = std::allocator<EntityType>;
#endif

using Entities = std::vector<EntityType, EntityAllocator>;
using RefEntities = std::vector<RefEntity>;

// EntityCollection: Storage container for entities, handles, and related data.
// Supports multiple independent collections for multi-threaded scenarios.
struct EntityCollection {
  Entities entities_DO_NOT_USE;
  Entities temp_entities;
  std::set<int> permanent_ids;
  std::unordered_map<EntityID, std::vector<EntityID>> owned_by_owner_;
  std::unordered_map<EntityID, EntityID> owner_of_;
  std::unordered_map<ComponentID, Entity *> singletonMap;

  // Handle store:
  // - stable slot table + generation counters
  // - id->slot mapping for O(1) EntityID resolution
  struct Slot {
    EntityType ent;
    EntityHandle::Slot gen = 1;
  };

  std::vector<Slot> slots;
  std::vector<EntityHandle::Slot> free_slots;
  std::vector<EntityHandle::Slot> id_to_slot;

  // Entity pool: pre-allocated entities for reuse, avoiding heap churn.
  Entities entity_pool_;
  size_t max_pool_size_ = 0;
  std::vector<EntityID> free_ids_;
  std::uint64_t session_generation_ = 0;

  struct CreationOptions {
    bool is_permanent;
  };

  // Bumped whenever an entity enters or leaves the slot table. An index built
  // at an older version is out of date.
  std::size_t version = 0;

  // Counters for the scaling test. An increment next to work that already
  // costs a virtual call or a std::function is not worth hiding behind a
  // define, and a claim about complexity nobody can count is just a claim.
  struct Stats {
    std::size_t index_considers = 0; // entities examined during a rebuild
    std::size_t index_rebuilds = 0;  // passes over the entity vector
    std::size_t bucket_resolves = 0; // handles turned back into entities
    std::size_t membership_rebuilds = 0;
    std::size_t membership_candidates = 0;
  };
  static Stats &stats() {
    static Stats s;
    return s;
  }

  // ---- Secondary indexes -------------------------------------------------
  // Rebuilt from the entity vector, never maintained incrementally. There is
  // no write interception on a component field (get<C>() hands out a mutable
  // reference), so an index kept up to date by hooks would go stale silently
  // the first time anyone assigned to the key. See invalidate_indexes().
  //
  // Buckets hold EntityHandle, not shared_ptr. A shared_ptr bucket would keep
  // a deleted entity alive with every component still attached, so a stale
  // bucket would hand back something indistinguishable from a live entity. A
  // handle fails the generation check and resolves to nothing instead.
  struct IndexBase {
    virtual ~IndexBase() = default;
    virtual void clear() = 0;
    virtual void consider(const Entity &e, EntityHandle h) = 0;
  };

  template <typename C, typename Key> struct Index : IndexBase {
    std::function<Key(const C &)> key_of;
    std::unordered_map<Key, std::vector<EntityHandle>> buckets;

    void clear() override { buckets.clear(); }
    void consider(const Entity &e, EntityHandle h) override {
      ++stats().index_considers;
      if (!e.has<C>())
        return;
      buckets[key_of(e.get<C>())].push_back(h);
    }
  };

  // mutable: an index is a cache of what the entities already say, so
  // refreshing one does not change the collection and a const query can do it.
  mutable std::unordered_map<ComponentID, std::unique_ptr<IndexBase>> indexes;
  mutable std::size_t indexed_version = static_cast<std::size_t>(-1);

  // Register once at startup. The key is whatever key_fn returns.
  template <typename C, typename KeyFn> void add_index(KeyFn key_fn) {
    using Key = std::decay_t<std::invoke_result_t<KeyFn, const C &>>;
    auto idx = std::make_unique<Index<C, Key>>();
    idx->key_of = std::move(key_fn);
    indexes[components::get_type_id<C>()] = std::move(idx);
    invalidate_indexes();
  }

  // Version gating sees entities appear and disappear. It cannot see a write
  // to an indexed field, because nothing in the ECS can. Call this after
  // assigning one.
  void invalidate_indexes() const {
    indexed_version = static_cast<std::size_t>(-1);
  }

  bool indexes_are_fresh() const {
    return indexes.empty() || indexed_version == version;
  }

  // One pass over the entities feeds every registered index. Doing it per
  // index is what the hand-rolled versions downstream ended up paying.
  void ensure_indexes_fresh() const {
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

  template <typename C, typename Key>
  const std::vector<EntityHandle> &indexed(const Key &key) const {
    static const std::vector<EntityHandle> none;
    ensure_indexes_fresh();

    const auto it = indexes.find(components::get_type_id<C>());
    if (it == indexes.end()) {
      log_error("indexed<{}>: no index registered, call add_index first",
                type_name<C>());
      return none;
    }
    // dynamic_cast rather than static_cast: asking with a key type the index
    // was not registered with is a silent wrong answer otherwise.
    auto *idx = dynamic_cast<Index<C, Key> *>(it->second.get());
    if (!idx) {
      log_error("indexed<{}>: key type does not match the registered index",
                type_name<C>());
      return none;
    }
    const auto found = idx->buckets.find(key);
    return found == idx->buckets.end() ? none : found->second;
  }

  // What the index means, as a plain predicate. A seeded query still runs
  // this, so seeding only ever narrows what gets walked and never changes the
  // answer, including when something else seeded first.
  template <typename C, typename Key>
  std::function<bool(const Entity &)> index_predicate(const Key &key) const {
    const auto it = indexes.find(components::get_type_id<C>());
    auto *idx = it == indexes.end()
                    ? nullptr
                    : dynamic_cast<Index<C, Key> *>(it->second.get());
    if (!idx) {
      log_error("index_predicate<{}>: no index registered for this key type",
                type_name<C>());
      return [](const Entity &) { return false; };
    }
    auto key_of = idx->key_of;
    return [key_of, key](const Entity &e) {
      return e.has<C>() && key_of(e.get<C>()) == key;
    };
  }

  struct MembershipStamp {
    std::size_t version = static_cast<std::size_t>(-1);
    std::size_t global_gen = static_cast<std::size_t>(-1);
    std::size_t component_gen = static_cast<std::size_t>(-1);
    std::size_t entity_size = static_cast<std::size_t>(-1);
  };
  mutable std::vector<Entities> membership_lists_;
  mutable std::vector<MembershipStamp> membership_stamps_;

  bool membership_is_fresh(ComponentID id) const {
    if (id >= membership_stamps_.size())
      return false;
    const MembershipStamp &s = membership_stamps_[id];
    return s.version == version &&
           s.global_gen ==
               COMPONENT_MUTATION_GEN.load(std::memory_order_relaxed) &&
           s.component_gen == component_mutation_gen(id) &&
           s.entity_size == entities_DO_NOT_USE.size();
  }

  void ensure_membership_fresh(ComponentID id) const {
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

  const Entities &membership_for(ComponentID id) const {
    static const Entities none;
    if (id >= max_num_components)
      return none;
    ensure_membership_fresh(id);
    if (id >= membership_lists_.size())
      return none;
    return membership_lists_[id];
  }

  Entities membership_candidates(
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

  // Bump a slot generation counter so old handles become stale.
  // Returns a non-zero generation (wraparound skips 0).
  static EntityHandle::Slot bump_gen(EntityHandle::Slot gen) {
    // Unsigned wraparound is well-defined; if we wrapped to 0, bump to 1.
    const EntityHandle::Slot next = gen + 1;
    return next + static_cast<EntityHandle::Slot>(next == 0);
  }

  void reserve_temp_space() { temp_entities.reserve(100); }

  void reserve_entities(size_t count) {
    max_pool_size_ = std::max(max_pool_size_, count * 2);
    entity_pool_.reserve(count);
    for (size_t i = 0; i < count; ++i) {
      entity_pool_.push_back(std::make_shared<Entity>(EntityID{-1}));
    }
  }

  size_t pool_size() const { return entity_pool_.size(); }

  EntityID alloc_entity_id() {
    if (!free_ids_.empty()) {
      EntityID id = free_ids_.back();
      free_ids_.pop_back();
      return id;
    }
    return ENTITY_ID_GEN++;
  }

  Entities &get_temp() { return temp_entities; }
  const Entities &get_temp() const { return temp_entities; }

  Entities &get_entities_for_mod() { return entities_DO_NOT_USE; }
  const Entities &get_entities() const { return entities_DO_NOT_USE; }

  // Allocate a slot index for a (merged) entity.
  // - Reuses a free slot if available
  // - Otherwise grows the slot table
  EntityHandle::Slot alloc_slot_index() {
    if (!free_slots.empty()) {
      const EntityHandle::Slot slot = free_slots.back();
      free_slots.pop_back();
      return slot;
    }
    slots.push_back(Slot{});
    return static_cast<EntityHandle::Slot>(slots.size() - 1);
  }

  // Ensure `id_to_slot[id]` is in-bounds.
  // New entries are initialized to INVALID_SLOT.
  void ensure_id_mapping_size(const EntityID id) {
    if (id < 0)
      return;
    const auto need = static_cast<std::size_t>(id) + 1;
    if (id_to_slot.size() < need) {
      id_to_slot.resize(need, EntityHandle::INVALID_SLOT);
    }
  }

  // Assign a stable slot to an entity (if it doesn't already have one).
  // Also updates the O(1) `EntityID -> slot` mapping.
  void assign_slot_to_entity(const EntityType &sp) {
    if (!sp)
      return;
    if (sp->ah_slot_index != EntityHandle::INVALID_SLOT) {
      // already assigned (should be rare in default config)
      ensure_id_mapping_size(sp->id);
      if (sp->id >= 0)
        id_to_slot[static_cast<std::size_t>(sp->id)] = sp->ah_slot_index;
      return;
    }

    const EntityHandle::Slot slot = alloc_slot_index();
    if (slot >= slots.size()) {
      log_error("alloc_slot_index returned out-of-range slot {}", slot);
      return;
    }
    slots[slot].ent = sp;
    sp->ah_slot_index = slot;
    // An entity entered the slot table, so any index built before now is short
    // one row. Bumping here rather than at each caller means a path added later
    // cannot forget to.
    ++version;

    ensure_id_mapping_size(sp->id);
    if (sp->id >= 0)
      id_to_slot[static_cast<std::size_t>(sp->id)] = slot;
  }

  // Invalidate an entity's slot and ID mapping (if any).
  // - Clears id_to_slot[entity.id]
  // - Clears slots[slot].ent
  // - Bumps slots[slot].gen (stales old handles)
  // - Adds slot back to the free list
  void invalidate_entity_slot_if_any(const EntityType &sp) {
    if (!sp)
      return;
    for (size_t c = sp->componentSet.next_set(0); c < max_num_components;
         c = sp->componentSet.next_set(c + 1))
      note_component_mutation(c);
    const EntityID id = sp->id;
    const EntityHandle::Slot slot = sp->ah_slot_index;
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

  // Return a stable handle for a currently-merged entity.
  // Returns invalid if the entity has no slot yet (temp pre-merge) or if the
  // slot doesn't currently point at this entity.
  EntityHandle handle_for(const Entity &e) const {
    const EntityHandle::Slot slot = e.ah_slot_index;
    if (slot == EntityHandle::INVALID_SLOT)
      return EntityHandle::invalid();

    if (slot >= slots.size())
      return EntityHandle::invalid();
    const Slot &s = slots[slot];
    if (!s.ent || s.ent.get() != &e)
      return EntityHandle::invalid();
    return {slot, s.gen};
  }

  // Resolve a handle into an entity reference (if still alive).
  // Returns empty if:
  // - handle is invalid
  // - slot is out of range
  // - generation mismatch (stale handle)
  // - slot is empty (entity deleted)
  OptEntity resolve(const EntityHandle h) const {
    if (h.is_invalid())
      return {};
    if (h.slot >= slots.size())
      return {};
    const Slot &s = slots[h.slot];
    if (s.gen != h.gen)
      return {};
    if (!s.ent)
      return {};
    return *s.ent;
  }

  Entity &createEntity() {
    return createEntityWithOptions({.is_permanent = false});
  }

  Entity &createPermanentEntity() {
    return createEntityWithOptions({.is_permanent = true});
  }

  Entity &createEntityWithOptions(const CreationOptions &options) {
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
    temp_entities.push_back(e);
    // Identity does not wait for the merge: handle_for works immediately, so a
    // caller building an entity and its children needs no mid-frame merge.
    assign_slot_to_entity(e);

    if (options.is_permanent) {
      permanent_ids.insert(e->id);
    }

    return *e;
  }

  void merge_entity_arrays() {
    if (temp_entities.empty())
      return;
    ++version;

    bool dropped_cleanup = false;
    for (const auto &entity : temp_entities) {
      if (!entity)
        continue;
      if (entity->cleanup) {
        // Dropped here rather than reaching cleanup()'s sweep, so this is the
        // only place its slot can be released.
        invalidate_entity_slot_if_any(entity);
        dropped_cleanup = true;
        continue;
      }
      entities_DO_NOT_USE.push_back(entity);
      assign_slot_to_entity(entity);
    }
    temp_entities.clear();
    // A dropped temp may have owned (or been owned by) a survivor; unlink it
    // now so no stale id is left for a recycled entity to inherit.
    if (dropped_cleanup)
      prune_ownership_to_live();
  }

  template <typename Component> void registerSingleton(Entity &ent) {
    const ComponentID id = components::get_type_id<Component>();

    if (singletonMap.contains(id)) {
      log_error("Already had registered singleton {}", type_name<Component>());
    }

    singletonMap.emplace(id, &ent);
    log_info("Registered singleton {} for {} ({})", ent.id,
             type_name<Component>(), id);
  }

  template <typename Component, typename... Args>
  Component &add_singleton(Args &&...args) {
    Entity &ent = createPermanentEntity();
    Component &cmp = ent.addComponent<Component>(std::forward<Args>(args)...);
    registerSingleton<Component>(ent);
    merge_entity_arrays();
    return cmp;
  }

  template <typename Component> RefEntity get_singleton() const {
    const ComponentID id = components::get_type_id<Component>();
    const auto it = singletonMap.find(id);
    if (it == singletonMap.end()) {
      // Warn once per component id, not every frame — a missing singleton is
      // queried per-frame and would otherwise flood the log.
      static std::unordered_set<ComponentID> warned;
      if (warned.insert(id).second) {
        log_warn("Singleton map is missing value for component {} ({}). Did "
                 "you register this component previously?",
                 id, type_name<Component>());
      }
      // Return a reference to a static dummy entity to avoid crash
      // This should never happen in proper usage, but prevents segfault
      static Entity dummy_entity;
      return dummy_entity;
    }
    auto *entity_ptr = it->second;
    if (!entity_ptr) {
      log_error("Singleton map contains null pointer for component {} ({})", id,
                type_name<Component>());
      static Entity dummy_entity;
      return dummy_entity;
    }
    return *entity_ptr;
  }

  // Null when there is no such singleton. It used to reach that null by taking
  // the address of a downcast of a null component on the dummy entity, which
  // is UB that clang and g++ happened to turn into the right answer. A build
  // with UBSan on, which is what zig c++ gives you in Debug, trapped on the
  // first singleton queried before registration and killed the process.
  // Callers that require the singleton want get_singleton_cmp_enforce, which
  // logs and aborts.
  template <typename Component> Component *get_singleton_cmp() const {
    Entity &ent = get_singleton<Component>();
    if (!ent.has<Component>())
      return nullptr;
    return &(ent.get<Component>());
  }

  template <typename Component>
  const Component *get_singleton_cmp_const() const {
    Entity &ent = get_singleton<Component>();
    if (!ent.has<Component>())
      return nullptr;
    return &(ent.get<Component>());
  }

  // get_singleton_cmp but for matching multiple singleton components at the same time
  template <typename... Components>
  std::tuple<Components *...> get_unique() const {
    return {get_singleton_cmp<Components>()...};
  }

  template <typename Component> Component &get_singleton_cmp_enforce() const {
    const ComponentID id = components::get_type_id<Component>();
    const auto it = singletonMap.find(id);
    if (it == singletonMap.end()) {
      log_error("get_singleton_cmp_enforce: Missing required singleton {} ({})",
                id, type_name<Component>());
      std::abort();
    }
    Entity &ent = *it->second;
    return ent.get<Component>();
  }

  // Empty when it is not registered, and quiet about it. get_singleton warns,
  // which is right when a caller needs the singleton and wrong here: the
  // iteration shortcut asks about components that are usually not one.
  OptEntity singleton_entity_if_registered(ComponentID id) const {
    const auto it = singletonMap.find(id);
    if (it == singletonMap.end() || !it->second)
      return {};
    return *it->second;
  }

  template <typename Component> bool has_singleton() const {
    const ComponentID id = components::get_type_id<Component>();
    return singletonMap.contains(id);
  }

  // Live means present in this collection (merged or still temp). The slot
  // table answers in O(1); the scan is only for a stale/absent slot and
  // breaks on the match.
  [[nodiscard]] Entity *entity_ptr_for_id(EntityID id) const {
    if (id < 0)
      return nullptr;
    const auto idx = static_cast<std::size_t>(id);
    if (idx < id_to_slot.size()) {
      const auto slot = id_to_slot[idx];
      if (slot != EntityHandle::INVALID_SLOT && slot < slots.size()) {
        if (const auto &sp = slots[slot].ent; sp && sp->id == id)
          return sp.get();
      }
    }
    for (const auto &sp : entities_DO_NOT_USE)
      if (sp && sp->id == id)
        return sp.get();
    for (const auto &sp : temp_entities)
      if (sp && sp->id == id)
        return sp.get();
    return nullptr;
  }
  [[nodiscard]] bool is_live_entity_id(EntityID id) const {
    return entity_ptr_for_id(id) != nullptr;
  }

  // Both ids must be live in this collection: a link recorded for a dead or
  // nonexistent id would otherwise be inherited by whatever entity later
  // recycles that id. Returns false (and links nothing) on rejection.
  bool declare_ownership(EntityID owner, EntityID owned) {
    if (owner < 0 || owned < 0 || owner == owned ||
        !is_live_entity_id(owner) || !is_live_entity_id(owned)) {
      log_warn("declare_ownership: owner={} owned={} rejected (negative, "
               "self, or not a live entity in this collection)",
               owner, owned);
      return false;
    }
    if (owner_of(owned) == owner)
      return true;
    release_ownership(owned);
    owned_by_owner_[owner].push_back(owned);
    owner_of_[owned] = owner;
    return true;
  }
  bool declare_ownership(Entity &owner, Entity &owned) {
    return declare_ownership(owner.id, owned.id);
  }

  // Undo declare_ownership for `owned`; returns whether one existed.
  bool release_ownership(EntityID owned) {
    auto it = owner_of_.find(owned);
    if (it == owner_of_.end())
      return false;
    auto kids = owned_by_owner_.find(it->second);
    if (kids != owned_by_owner_.end()) {
      auto &v = kids->second;
      v.erase(std::remove(v.begin(), v.end(), owned), v.end());
      if (v.empty())
        owned_by_owner_.erase(kids);
    }
    owner_of_.erase(it);
    return true;
  }

  [[nodiscard]] EntityID owner_of(EntityID owned) const {
    auto it = owner_of_.find(owned);
    return it == owner_of_.end() ? -1 : it->second;
  }
  [[nodiscard]] std::vector<EntityID> owned_entities(EntityID owner) const {
    auto it = owned_by_owner_.find(owner);
    return it == owned_by_owner_.end() ? std::vector<EntityID>{} : it->second;
  }

  // Flag every owned descendant of a cleanup-flagged entity, cycle-safe.
  // Kids resolve through the slot table, so this costs O(owned), not
  // O(owned * entities).
  void expand_cleanup_to_owned() {
    if (owned_by_owner_.empty())
      return;
    std::vector<EntityID> queue;
    std::unordered_set<EntityID> seen;
    auto seed = [&](const Entities &ents) {
      for (const auto &sp : ents)
        if (sp && sp->cleanup && seen.insert(sp->id).second)
          queue.push_back(sp->id);
    };
    seed(entities_DO_NOT_USE);
    seed(temp_entities);
    for (size_t i = 0; i < queue.size(); ++i) {
      auto it = owned_by_owner_.find(queue[i]);
      if (it == owned_by_owner_.end())
        continue;
      for (EntityID kid : it->second) {
        if (!seen.insert(kid).second)
          continue;
        // Queue even a kid that no longer resolves: its own owned list may
        // still reach live descendants.
        queue.push_back(kid);
        if (Entity *kid_ptr = entity_ptr_for_id(kid))
          kid_ptr->cleanup = true;
      }
    }
  }

  void prune_ownership_to_live() {
    if (owned_by_owner_.empty() && owner_of_.empty())
      return;
    std::unordered_set<EntityID> live;
    live.reserve(entities_DO_NOT_USE.size() + temp_entities.size());
    for (const auto &sp : entities_DO_NOT_USE)
      if (sp)
        live.insert(sp->id);
    for (const auto &sp : temp_entities)
      if (sp)
        live.insert(sp->id);
    for (auto it = owned_by_owner_.begin(); it != owned_by_owner_.end();) {
      if (!live.count(it->first)) {
        it = owned_by_owner_.erase(it);
        continue;
      }
      auto &v = it->second;
      v.erase(std::remove_if(v.begin(), v.end(),
                             [&](EntityID id) { return !live.count(id); }),
              v.end());
      if (v.empty())
        it = owned_by_owner_.erase(it);
      else
        ++it;
    }
    for (auto it = owner_of_.begin(); it != owner_of_.end();)
      it = (live.count(it->first) && live.count(it->second))
               ? std::next(it)
               : owner_of_.erase(it);
  }

  void clear_ownership() {
    owned_by_owner_.clear();
    owner_of_.clear();
  }

  // The ownership half of a contents swap: any swap_contents (staged
  // restore) that swaps the entity/slot state must call this so the links
  // travel with the entities they name instead of staying behind.
  void swap_ownership_maps(EntityCollection &other) {
    owned_by_owner_.swap(other.owned_by_owner_);
    owner_of_.swap(other.owner_of_);
  }

  void markIDForCleanup(const int e_id) {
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

  void cleanup() {
    expand_cleanup_to_owned();
    merge_entity_arrays();
    Entities &entities = get_entities_for_mod();

    // Build a set of entity pointers that are registered as singletons.
    // This lets us skip the singletonMap scan for the vast majority of
    // entities that are not singletons.
    std::unordered_set<Entity *> singleton_entities;
    singleton_entities.reserve(singletonMap.size());
    for (const auto &[_, ptr] : singletonMap) {
      singleton_entities.insert(ptr);
    }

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
      // Remove any singleton registrations pointing at this entity,
      // but only if this entity is actually a singleton.
      if (sp && singleton_entities.count(sp.get())) {
        Entity *removed_ptr = sp.get();
        for (auto it = singletonMap.begin(); it != singletonMap.end();) {
          if (it->second == removed_ptr) {
            it = singletonMap.erase(it);
          } else {
            ++it;
          }
        }
        singleton_entities.erase(removed_ptr);
      }
      // invalidate removed entity slot/id mapping
      invalidate_entity_slot_if_any(entities[read]);

      EntityType removed = std::move(entities[read]);
      if (removed) {
        EntityID old_id = removed->id;
        if (old_id >= 0) {
          free_ids_.push_back(old_id);
        }
        if (entity_pool_.size() < max_pool_size_) {
          entity_pool_.push_back(std::move(removed));
        }
      }
    }
    entities.resize(write);
    prune_ownership_to_live();
  }

  void delete_all_entities_NO_REALLY_I_MEAN_ALL() {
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
    clear_ownership();
  }

  std::uint64_t session_generation() const { return session_generation_; }

  void reset_for_new_session() {
    delete_all_entities_NO_REALLY_I_MEAN_ALL();
    slots.clear();
    free_slots.clear();
    id_to_slot.clear();
    free_ids_.clear();
    entity_pool_.clear();
    for (auto &[_, idx] : indexes)
      idx->clear();
    indexed_version = static_cast<std::size_t>(-1);
    ++version;
    ENTITY_ID_GEN.store(0);
    ++session_generation_;
  }

  void delete_all_entities(const bool include_permanent) {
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
    prune_ownership_to_live();
  }

  // Rebuild the handle store (slots/free list/id mapping) from the current
  // `entities_DO_NOT_USE` contents. This is intended for integration points
  // that bulk-replace the entity list (e.g., loading a snapshot).
  //
  // Note: this does NOT preserve handle values across rebuilds; it creates a
  // fresh slot table consistent with the current entities.
  void rebuild_handle_store_from_entities() {
    // Every handle recorded anywhere is about to mean something else, and
    // clearing to an empty entity list would otherwise bump nothing.
    ++version;
    slots.clear();
    free_slots.clear();
    id_to_slot.clear();

    // Ensure entities don't think they already have a slot.
    for (auto &sp : entities_DO_NOT_USE) {
      if (!sp)
        continue;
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
    // The entity list may have been bulk-replaced behind our back: links
    // naming entities that are no longer here must not survive the rebuild.
    prune_ownership_to_live();
  }

  // Replace the entire entity list with a new one and rebuild handle/id
  // indices accordingly.
  void replace_all_entities(Entities new_entities) {
    // Clear all runtime-only state.
    entities_DO_NOT_USE.clear();
    temp_entities.clear();
    permanent_ids.clear();
    singletonMap.clear();
    clear_ownership();

    // Replace and rebuild indices.
    entities_DO_NOT_USE = std::move(new_entities);
    rebuild_handle_store_from_entities();
  }

  OptEntity getEntityForID(const EntityID id) const {
    if (id == -1)
      return {};

    if (id >= 0) {
      const std::size_t idx = static_cast<std::size_t>(id);
      if (idx < id_to_slot.size()) {
        const EntityHandle::Slot slot = id_to_slot[idx];
        if (slot != EntityHandle::INVALID_SLOT && slot < slots.size()) {
          if (const auto &sp = slots[slot].ent; sp && sp->id == id) {
            return *sp;
          }
        }
      }
    }

// In debug builds we can do an expensive scan to help catch missing mapping
// updates during development/integration. Release builds should never scan.
#if defined(AFTER_HOURS_DEBUG)
    log_warn("getEntityForID fallback scan for id={} (id_to_slot.size={}, "
             "slots.size={})",
             id, id_to_slot.size(), slots.size());
    for (const auto &e : get_entities()) {
      if (!e)
        continue;
      if (e->id == id)
        return *e;
    }
#endif
    return {};
  }

  Entity &getEntityForIDEnforce(const EntityID id) const {
    auto opt_ent = getEntityForID(id);
    return opt_ent.asE();
  }

  // Fast path is the O(1) id_to_slot lookup; the scan is a fallback for
  // entities whose slot mapping is stale or absent (e.g. not yet merged).
  std::shared_ptr<Entity> getEntityAsSharedPtr(const Entity &entity) const {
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
};

} // namespace afterhours
