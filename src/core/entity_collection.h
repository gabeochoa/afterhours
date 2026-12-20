#pragma once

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

#ifdef AFTER_HOURS_ENTITY_ALLOC_DEBUG
#include "../debug_allocator.h"
#endif
#include "../config.h"
#include "../logging.h"
#include "../type_name.h"
#include "base_component.h"
#include "entity.h"
#include "entity_handle.h"

// Membership, indexes, slots, creation, merge, cleanup, level scopes,
// sessions and the handle store are defined in entity_collection_impl.h:
// inline in header-only mode, once in the static library in compiled mode
// (see docs/compiled_mode.md). What stays is what a frame calls per entity
// or per widget: slot_for, handle_for, resolve and getEntityForID with its
// O(1) fast path, the freshness predicates, and the one-line accessors and
// creation forwards. The index and singleton templates stay because they
// are templates; the component-id cores under the singleton templates are
// item 45's, and singleton_entity_if_registered stays with them so that
// change and this one do not both rewrite that seam.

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
  std::uint64_t session_generation_ = 0;

  // Level scopes activated on this collection, innermost last (see
  // level_scope.h). The stack lives on the collection rather than in
  // thread-local storage for two reasons: a collection nobody tracked
  // never stamps its entities, and cancelling an inner load restores
  // the level underneath without either scope knowing about the other.
  std::vector<LevelScopeId> level_scope_stack_;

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
  void ensure_indexes_fresh() const;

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

  void ensure_membership_fresh(ComponentID id) const;

  const Entities &membership_for(ComponentID id) const;

  Entities membership_candidates(
      const std::vector<ComponentID> &ids) const;

  // Bump a slot generation counter so old handles become stale.
  // Returns a non-zero generation (wraparound skips 0).
  static EntityHandle::Slot bump_gen(EntityHandle::Slot gen) {
    // Unsigned wraparound is well-defined; if we wrapped to 0, bump to 1.
    const EntityHandle::Slot next = gen + 1;
    return next + static_cast<EntityHandle::Slot>(next == 0);
  }

  void reserve_temp_space() { temp_entities.reserve(100); }

  void reserve_entities(size_t count);

  size_t pool_size() const { return entity_pool_.size(); }

  EntityID alloc_entity_id() { return detail::alloc_entity_id(); }

  static std::size_t free_id_count();

  Entities &get_temp() { return temp_entities; }
  const Entities &get_temp() const { return temp_entities; }

  Entities &get_entities_for_mod() { return entities_DO_NOT_USE; }
  const Entities &get_entities() const { return entities_DO_NOT_USE; }

  // Allocate a slot index for a (merged) entity.
  // - Reuses a free slot if available
  // - Otherwise grows the slot table
  EntityHandle::Slot alloc_slot_index();

  // Ensure `id_to_slot[id]` is in-bounds.
  // New entries are initialized to INVALID_SLOT.
  void ensure_id_mapping_size(const EntityID id);

  // This collection's slot for an entity, which needn't be the entity's own
  // ah_slot_index when another collection owns it.
  EntityHandle::Slot slot_for(const Entity &e) const {
    if (e.id < 0 || static_cast<std::size_t>(e.id) >= id_to_slot.size())
      return EntityHandle::INVALID_SLOT;
    const EntityHandle::Slot slot =
        id_to_slot[static_cast<std::size_t>(e.id)];
    if (slot == EntityHandle::INVALID_SLOT || slot >= slots.size())
      return EntityHandle::INVALID_SLOT;
    return slots[slot].ent && slots[slot].ent.get() == &e
               ? slot
               : EntityHandle::INVALID_SLOT;
  }

  bool owns(const Entity &e) const {
    return e.ah_owner_collection == this || e.ah_owner_collection == nullptr;
  }

  // Assign a stable slot in this collection, whether it owns the entity or
  // only aliases it. Also updates the O(1) `EntityID -> slot` mapping.
  void assign_slot_to_entity(const EntityType &sp);

  // Invalidate an entity's slot and ID mapping (if any).
  // - Clears id_to_slot[entity.id]
  // - Clears slots[slot].ent
  // - Bumps slots[slot].gen (stales old handles)
  // - Adds slot back to the free list
  void invalidate_entity_slot_if_any(const EntityType &sp);

  // Return a stable handle for a currently-merged entity.
  // Returns invalid if the entity has no slot yet (temp pre-merge) or if the
  // slot doesn't currently point at this entity.
  EntityHandle handle_for(const Entity &e) const {
    const EntityHandle::Slot slot = slot_for(e);
    if (slot == EntityHandle::INVALID_SLOT)
      return EntityHandle::invalid();
    return {slot, slots[slot].gen};
  }

  EntityType shared_ptr_for(const Entity &e) const {
    const EntityHandle::Slot slot = slot_for(e);
    return slot == EntityHandle::INVALID_SLOT ? EntityType{}
                                               : slots[slot].ent;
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

  // ---- Level scopes ------------------------------------------------------
  // LevelScope (level_scope.h) owns the callbacks and the phase order;
  // the collection only knows which load new entities belong to and how
  // to destroy that load's entities without touching anything else.

  [[nodiscard]] LevelScopeId current_level_scope_id() const {
    return level_scope_stack_.empty() ? NO_LEVEL_SCOPE
                                      : level_scope_stack_.back();
  }

  // Make `id` the load new entities join. A scope already on the stack
  // moves to the top instead of appearing twice, so reactivating the
  // level underneath a cancelled load does what it looks like.
  void activate_level_scope(LevelScopeId id);

  // Drop `id` wherever it sits. Whatever was underneath becomes current
  // again, and scopes above it stay above.
  void deactivate_level_scope(LevelScopeId id);

  // Entities a level cleanup for `id` would destroy: stamped with it and
  // not permanent, across both the merged and the pending lists.
  [[nodiscard]] std::size_t
  count_level_scope_entities(LevelScopeId id) const;

  Entity &createEntity() {
    return createEntityWithOptions({.is_permanent = false});
  }

  Entity &createPermanentEntity() {
    return createEntityWithOptions({.is_permanent = true});
  }

  Entity &createEntityWithOptions(const CreationOptions &options);

  void merge_entity_arrays();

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

  void markIDForCleanup(const int e_id);

private:
  // Build a set of entity pointers that are registered as singletons.
  // This lets a sweep skip the singletonMap scan for the vast majority of
  // entities that are not singletons.
  std::unordered_set<Entity *> singleton_entity_set() const;

  // Finish removing one entity both sweeps share: deregister its
  // singletons, stale its handle, free its id, and pool the shell.
  // `destroy_components` is what separates level cleanup from cleanup().
  // The ordinary sweep leaves components on the pooled shell until
  // recycle, which is fine for one dead entity and wrong for a level,
  // whose component destructors have to run in the destroy phase rather
  // than whenever some later load happens to reuse the shell.
  void retire_removed_entity(
      EntityType removed,
      std::unordered_set<Entity *> &singleton_entities,
      bool destroy_components);

  std::size_t destroy_level_scope_from(
      Entities &entities, LevelScopeId id,
      std::unordered_set<Entity *> &singleton_entities);

public:
  void cleanup();

  // Destroy only the entities one level load created, in both lists, and
  // return how many went. Everything else stays exactly as it was,
  // including entities another load owns, unscoped and permanent
  // entities, and unrelated entities already marked for cleanup -- their
  // removal still belongs to the next cleanup(), not to this switch.
  // Handles stale and indexes see the version bump, so nothing built
  // from the old level resolves afterwards.
  std::size_t destroy_level_scope_entities(LevelScopeId id);

  void delete_all_entities_NO_REALLY_I_MEAN_ALL();

  std::uint64_t session_generation() const { return session_generation_; }

  void reset_for_new_session();

  void delete_all_entities(const bool include_permanent);

  // Rebuild the handle store (slots/free list/id mapping) from the current
  // `entities_DO_NOT_USE` contents. This is intended for integration points
  // that bulk-replace the entity list (e.g., loading a snapshot).
  //
  // Note: this does NOT preserve handle values across rebuilds; it creates a
  // fresh slot table consistent with the current entities.
  void rebuild_handle_store_from_entities();

  // Replace the entire entity list with a new one and rebuild handle/id
  // indices accordingly.
  void replace_all_entities(Entities new_entities);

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
  std::shared_ptr<Entity> getEntityAsSharedPtr(const Entity &entity) const;
};

} // namespace afterhours

#ifndef AH_COMPILED
#include "entity_collection_impl.h"
#endif
