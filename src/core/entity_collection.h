#pragma once

#include <algorithm>
#include <atomic>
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

namespace detail {

// Which collections exist, and whether an entity has ever entered each
// one. A session reset needs to know whether restarting the shared id
// generator would hand a live world's ids to a new one, and it can't
// learn that by reading another collection's entity vector -- another
// thread owns that vector. So each collection registers one of these
// at construction and flips its own atomic flag before it allocates
// its first id.
//
// "Live" means an entity entered and no reset or delete-everything has
// emptied it since. A collection nobody used -- the default one in a
// server that binds its own worlds, say -- doesn't block anything. One
// emptied by ordinary cleanup still counts, which is conservative in
// the direction that can't corrupt identity.
//
// The registration is a separate object behind a unique_ptr so moving
// a collection stays an ordinary move: the registration, flag and all,
// travels with the entities.
struct CollectionIdentity {
  std::atomic<bool> live{false};

  CollectionIdentity();
  ~CollectionIdentity();
  CollectionIdentity(const CollectionIdentity &) = delete;
  CollectionIdentity &operator=(const CollectionIdentity &) = delete;
};

// Leaked on purpose. The default collection dies during static
// destruction, in an order nobody controls, and its registration has
// to find a live mutex to unregister from -- the first version of this
// aborted at exit with "mutex lock failed".
inline std::mutex &collections_mutex() {
  static std::mutex *m = new std::mutex();
  return *m;
}
inline std::set<CollectionIdentity *> &collections() {
  static auto *all = new std::set<CollectionIdentity *>();
  return *all;
}
inline CollectionIdentity::CollectionIdentity() {
  std::lock_guard<std::mutex> lock(collections_mutex());
  collections().insert(this);
}
inline CollectionIdentity::~CollectionIdentity() {
  std::lock_guard<std::mutex> lock(collections_mutex());
  collections().erase(this);
}

// Restart shared entity identity, but only when `self` is the one live
// collection. Both locks are held across the check and the restart: a
// collection constructed meanwhile waits on the registry, and an
// allocation meanwhile waits on the free list, so neither can slip an
// id into the window between deciding and restarting. Returns whether
// the restart happened.
inline bool restart_entity_ids_if_alone(CollectionIdentity &self) {
  std::lock_guard<std::mutex> registry(collections_mutex());
  std::lock_guard<std::mutex> identity(free_entity_ids_mutex());
  for (const CollectionIdentity *other : collections())
    if (other != &self && other->live.load())
      return false;
  free_entity_ids().clear();
  ENTITY_ID_GEN.store(0);
  return true;
}

} // namespace detail

// EntityCollection: Storage container for entities, handles, and related
// data. One thread owns a collection at a time; different collections
// may run on different threads at once (docs/concurrent-worlds.md).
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
  std::unique_ptr<detail::CollectionIdentity> identity_ =
      std::make_unique<detail::CollectionIdentity>();

  // A moved-from collection that gets used again registers afresh.
  detail::CollectionIdentity &identity() {
    if (!identity_)
      identity_ = std::make_unique<detail::CollectionIdentity>();
    return *identity_;
  }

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
  // Atomic, because they're process-wide and every world's queries
  // bump them. They stay totals across worlds rather than per-world
  // answers, so a test that wants an exact delta has to be the only
  // world running.
  struct Stats {
    std::atomic<std::size_t> index_considers{0}; // entities examined
    std::atomic<std::size_t> index_rebuilds{0};  // passes over entities
    std::atomic<std::size_t> bucket_resolves{0}; // handles resolved
    std::atomic<std::size_t> membership_rebuilds{0};
    std::atomic<std::size_t> membership_candidates{0};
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

  EntityID alloc_entity_id() { return detail::alloc_entity_id(); }

  static std::size_t free_id_count() {
    std::lock_guard<std::mutex> lock(detail::free_entity_ids_mutex());
    return detail::free_entity_ids().size();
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
  void assign_slot_to_entity(const EntityType &sp) {
    if (!sp)
      return;
    identity().live.store(true);
    if (slot_for(*sp) != EntityHandle::INVALID_SLOT)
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
  void activate_level_scope(LevelScopeId id) {
    if (id == NO_LEVEL_SCOPE)
      return;
    deactivate_level_scope(id);
    level_scope_stack_.push_back(id);
  }

  // Drop `id` wherever it sits. Whatever was underneath becomes current
  // again, and scopes above it stay above.
  void deactivate_level_scope(LevelScopeId id) {
    std::erase(level_scope_stack_, id);
  }

  // Entities a level cleanup for `id` would destroy: stamped with it and
  // not permanent, across both the merged and the pending lists.
  [[nodiscard]] std::size_t
  count_level_scope_entities(LevelScopeId id) const {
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

  Entity &createEntity() {
    return createEntityWithOptions({.is_permanent = false});
  }

  Entity &createPermanentEntity() {
    return createEntityWithOptions({.is_permanent = true});
  }

  Entity &createEntityWithOptions(const CreationOptions &options) {
    // Before the allocation below, so a reset deciding whether it may
    // restart identity either sees this collection live or finishes
    // before this thread can take an id.
    identity().live.store(true);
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

  void merge_entity_arrays() {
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
      // Warn once per component type, not every frame — a missing
      // singleton is queried per-frame and would otherwise flood the
      // log. This instantiation is one type, so one atomic flag does
      // what a shared set did, without worlds racing to insert in it.
      static std::atomic<bool> warned{false};
      if (!warned.exchange(true)) {
        log_warn("Singleton map is missing value for component {} ({}). Did "
                 "you register this component previously?",
                 id, type_name<Component>());
      }
      // A dummy with no id, so it can never be mistaken for -- or
      // collide with, after a reset -- an entity somebody created.
      static Entity dummy_entity{EntityID{-1}};
      return dummy_entity;
    }
    auto *entity_ptr = it->second;
    if (!entity_ptr) {
      log_error("Singleton map contains null pointer for component {} ({})", id,
                type_name<Component>());
      static Entity dummy_entity{EntityID{-1}};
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

private:
  // Build a set of entity pointers that are registered as singletons.
  // This lets a sweep skip the singletonMap scan for the vast majority of
  // entities that are not singletons.
  std::unordered_set<Entity *> singleton_entity_set() const {
    std::unordered_set<Entity *> singleton_entities;
    singleton_entities.reserve(singletonMap.size());
    for (const auto &[_, ptr] : singletonMap) {
      singleton_entities.insert(ptr);
    }
    return singleton_entities;
  }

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

  std::size_t destroy_level_scope_from(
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

public:
  void cleanup() {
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

  // Destroy only the entities one level load created, in both lists, and
  // return how many went. Everything else stays exactly as it was,
  // including entities another load owns, unscoped and permanent
  // entities, and unrelated entities already marked for cleanup -- their
  // removal still belongs to the next cleanup(), not to this switch.
  // Handles stale and indexes see the version bump, so nothing built
  // from the old level resolves afterwards.
  std::size_t destroy_level_scope_entities(LevelScopeId id) {
    if (id == NO_LEVEL_SCOPE)
      return 0;
    std::unordered_set<Entity *> singleton_entities = singleton_entity_set();
    // Pending entities are the newest ones, so they go first.
    return destroy_level_scope_from(temp_entities, id, singleton_entities) +
           destroy_level_scope_from(entities_DO_NOT_USE, id,
                                    singleton_entities);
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
    // Deleting everything ends every level with it, whether this came
    // from shutdown() or a session reset. A scope left on the stack
    // would stamp whatever the next session creates with a dead load.
    level_scope_stack_.clear();
    identity().live.store(false);
  }

  std::uint64_t session_generation() const { return session_generation_; }

  // Empty this world completely, and give it identical ids back when
  // that's possible without lying to a neighbour.
  //
  // Entity ids come from one process-wide generator and free list, so
  // restarting them at 0 is only safe when no other collection is
  // live. Alone, this does exactly what it always did: rebuilding the
  // same world in the same order reproduces the same ids and handles.
  // Beside a live world it can't, and the old code restarted anyway --
  // the rebuilt guest took ids the keeper was still holding. Now the
  // reset returns the ids this collection owned to the shared free
  // list and leaves the generator alone, so the rebuild is the same
  // world with ids drawn from the pool. Borrowed entities keep theirs:
  // an alias recycling the UI root's id would be the same bug wearing
  // a different hat.
  void reset_for_new_session() {
    std::vector<EntityID> owned_ids;
    std::unordered_set<const Entity *> seen;
    for (const Entities *list : {&entities_DO_NOT_USE, &temp_entities})
      for (const auto &sp : *list)
        if (sp && owns(*sp) && seen.insert(sp.get()).second)
          owned_ids.push_back(sp->id);

    delete_all_entities_NO_REALLY_I_MEAN_ALL();
    slots.clear();
    free_slots.clear();
    id_to_slot.clear();
    entity_pool_.clear();
    for (auto &[_, idx] : indexes)
      idx->clear();
    indexed_version = static_cast<std::size_t>(-1);
    ++version;
    if (!detail::restart_entity_ids_if_alone(identity()))
      for (const EntityID id : owned_ids)
        detail::free_entity_id(id);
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

    // Ensure owned entities don't think they already have a slot. An alias
    // keeps whatever slot its owner gave it.
    for (auto &sp : entities_DO_NOT_USE) {
      if (sp && sp->ah_owner_collection == this)
        sp->ah_slot_index = EntityHandle::INVALID_SLOT;
    }

    for (auto &sp : entities_DO_NOT_USE) {
      if (!sp)
        continue;
      // Even an entity already marked for cleanup holds an id until a
      // sweep takes it.
      identity().live.store(true);
      if (sp->cleanup)
        continue;
      for (size_t c = sp->componentSet.next_set(0); c < max_num_components;
           c = sp->componentSet.next_set(c + 1))
        note_component_mutation(c);
      assign_slot_to_entity(sp);
    }
  }

  // Replace the entire entity list with a new one and rebuild handle/id
  // indices accordingly.
  void replace_all_entities(Entities new_entities) {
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
