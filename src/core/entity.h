#pragma once

#include <array>
#include <atomic>
#include <bitset>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string_view>
#include <type_traits>
#include <vector>

#include "../logging.h"
#include "../config.h"
#include "../type_name.h"
#include "base_component.h"
#include "bitset.h"
#include "entity_handle.h"
#include "pointer_policy.h"

namespace afterhours {
using TagId = std::uint8_t;
using TagBitset = std::bitset<AFTER_HOURS_MAX_ENTITY_TAGS>;
template <typename Base, typename Derived> bool child_of(Derived *derived) {
  return dynamic_cast<Base *>(derived) != nullptr;
}

using ComponentBitSet = Bitset<max_num_components>;
using ComponentArray =
    std::array<std::unique_ptr<BaseComponent>, max_num_components>;
using EntityID = int;

// Identity of one LevelScope load (level_scope.h), not of a level: loading
// Park a second time mints a fresh id, so the two loads can never destroy
// each other's entities or fire each other's callbacks. Zero means the
// entity belongs to no level and level cleanup leaves it alone.
using LevelScopeId = std::uint64_t;
constexpr LevelScopeId NO_LEVEL_SCOPE = 0;

inline std::atomic_int ENTITY_ID_GEN = 0;

struct EntityCollection;

namespace detail {
// Entity IDs are process-wide, so their free list has to be too. A list per
// collection handed the same ID to two collections, and a shared entity such
// as the UI root was freed twice.
inline std::mutex &free_entity_ids_mutex() {
  static std::mutex m;
  return m;
}
inline std::vector<EntityID> &free_entity_ids() {
  static std::vector<EntityID> ids;
  return ids;
}
inline EntityID alloc_entity_id() {
  std::lock_guard<std::mutex> lock(free_entity_ids_mutex());
  auto &ids = free_entity_ids();
  if (!ids.empty()) {
    const EntityID id = ids.back();
    ids.pop_back();
    return id;
  }
  return ENTITY_ID_GEN++;
}
inline void free_entity_id(EntityID id) {
  if (id < 0)
    return;
  std::lock_guard<std::mutex> lock(free_entity_ids_mutex());
  free_entity_ids().push_back(id);
}
inline void clear_free_entity_ids() {
  std::lock_guard<std::mutex> lock(free_entity_ids_mutex());
  free_entity_ids().clear();
}
} // namespace detail

inline std::atomic<std::size_t> COMPONENT_MUTATION_GEN = 0;
inline void note_component_mutation() {
  COMPONENT_MUTATION_GEN.fetch_add(1, std::memory_order_relaxed);
}

inline std::array<std::atomic<std::size_t>, max_num_components>
    COMPONENT_MUTATION_GENS{};
inline void note_component_mutation(ComponentID id) {
  if (id < max_num_components)
    COMPONENT_MUTATION_GENS[id].fetch_add(1, std::memory_order_relaxed);
}
inline std::size_t component_mutation_gen(ComponentID id) {
  if (id >= max_num_components)
    return 0;
  return COMPONENT_MUTATION_GENS[id].load(std::memory_order_relaxed);
}

// Public per-type membership-generation spelling of component_mutation_gen.
[[nodiscard]] inline std::size_t component_generation(ComponentID id) {
  return component_mutation_gen(id);
}

template <typename T>
[[nodiscard]] std::size_t component_generation() {
  return component_generation(components::get_type_id<T>());
}

struct Entity {
  EntityID id;
  int entity_type = 0;
  // App-owned word in the header cache line: the library never reads it, so
  // a per-frame stamp costs no componentArray/heap chase. Cleared on recycle.
  std::uint64_t user_data = 0;

  // Runtime-only metadata used by the handle-based store. The slot belongs
  // to the owning collection only: another collection may alias this entity,
  // as the default collection does with the UI root, but it keeps its own
  // slot in its own table rather than borrowing this one.
  EntityHandle::Slot ah_slot_index = EntityHandle::INVALID_SLOT;
  EntityCollection *ah_owner_collection = nullptr;

  ComponentBitSet componentSet;
  ComponentArray componentArray;

  TagBitset tags{};
  bool cleanup = false;

  // Which level load created this entity, stamped by the collection at
  // creation time. Only level cleanup reads it, so it lives down here
  // rather than in the header cache line.
  LevelScopeId level_scope_id = NO_LEVEL_SCOPE;

  Entity() : id(ENTITY_ID_GEN++) {}
  explicit Entity(EntityID id_) : id(id_) {}
  Entity(const Entity &) = delete;
  Entity(Entity &&other) noexcept = default;

  virtual ~Entity() {}

  // Run every component destructor now, rather than whenever the shell
  // leaves the entity pool. Level cleanup needs the destructors inside
  // its destroy phase; recycle() needs the same walk before reuse.
  void clear_components() {
    for (size_t i = componentSet.next_set(0); i < max_num_components;
         i = componentSet.next_set(i + 1)) {
      note_component_mutation(i);
      componentArray[i].reset();
    }
    componentSet.reset();
  }

  void recycle(EntityID new_id) {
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

  // Component-id cores. The typed spellings below keep the casts and the
  // type names; lookup, removal, and installation are one body each instead
  // of one per component, and the AFTER_HOURS_DEBUG logging behind them is
  // one set of format calls rather than a set per component. An id is a
  // component id from components::get_type_id<T>(), and matching it to the
  // type actually installed is the caller's job, as it is for componentArray.
  [[nodiscard]] bool has_id(const ComponentID component_id) const {
    return component_id < max_num_components &&
           componentSet.test(component_id);
  }

  [[nodiscard]] BaseComponent *get_id(const ComponentID component_id) {
    return component_id < max_num_components
               ? componentArray[component_id].get()
               : nullptr;
  }

  [[nodiscard]] const BaseComponent *
  get_id(const ComponentID component_id) const {
    return component_id < max_num_components
               ? componentArray[component_id].get()
               : nullptr;
  }

  // Quiet and idempotent. removeComponent<T>() is the spelling that logs.
  void remove_id(const ComponentID component_id) {
    if (!has_id(component_id))
      return;
    componentSet.set(component_id, false);
    componentArray[component_id].reset();
    note_component_mutation(component_id);
  }

  void install_id(const ComponentID component_id,
                  std::unique_ptr<BaseComponent> component) {
    if (component_id >= max_num_components)
      return;
    componentArray[component_id] = std::move(component);
    componentSet.set(component_id, true);
    note_component_mutation(component_id);
  }

  template <typename T> [[nodiscard]] bool has() const {
#if defined(AFTER_HOURS_DEBUG)
    return has_id_logged(components::get_type_id<T>(), type_name<T>());
#else
    return has_id(components::get_type_id<T>());
#endif
  }

  template <typename T> [[nodiscard]] bool has_child_of() const {
#if defined(AFTER_HOURS_DEBUG)
    log_child_check(components::get_type_id<T>(), type_name<T>());
#endif
    // Exactly T is the common case and needs no scan at all.
    if (has_id(components::get_type_id<T>()))
      return true;

    // Nothing can derive from a final type, so there is nothing left to find.
    // The compiler enforces that, unlike a comment saying so.
    if constexpr (std::is_final_v<T>)
      return false;

    // Otherwise it can only be a subclass, stored under its own id. Walk the
    // slots that hold something rather than asking all 128.
    for (size_t i = componentSet.next_set(0); i < max_num_components;
         i = componentSet.next_set(i + 1)) {
      if (child_of<T>(componentArray[i].get())) {
        return true;
      }
    }
    return false;
  }

  template <typename A, typename B, typename... Rest> bool has() const {
    return has<A>() && has<B, Rest...>();
  }

  template <typename T> [[nodiscard]] bool is_missing() const {
    return !has<T>();
  }

  template <typename A> bool is_missing_any() const { return is_missing<A>(); }

  template <typename A, typename B, typename... Rest>
  bool is_missing_any() const {
    return is_missing<A>() || is_missing_any<B, Rest...>();
  }

  template <typename A> bool has_any() const { return has<A>(); }

  template <typename A, typename B, typename... Rest> bool has_any() const {
    return has<A>() || has_any<B, Rest...>();
  }

  template <typename T> void removeComponent() {
    const ComponentID component_id = components::get_type_id<T>();
#if defined(AFTER_HOURS_DEBUG)
    if (!note_removing_id(component_id, type_name<T>()))
      return;
#endif
    remove_id(component_id);
  }

  template <typename T, typename... TArgs> T &addComponent(TArgs &&...args) {
    const ComponentID component_id = components::get_type_id<T>();
#if defined(AFTER_HOURS_DEBUG)
    // Before constructing, so a duplicate still aborts without running the
    // component constructor.
    note_adding_id(component_id, type_name<T>());
#endif
    install_id(component_id,
               std::make_unique<T>(std::forward<TArgs>(args)...));
#if defined(AFTER_HOURS_DEBUG)
    log_component_set();
#endif
    return get<T>();
  }

  template <typename T, typename... TArgs>
  T &addComponentIfMissing(TArgs &&...args) {
    if (this->has<T>())
      return this->get<T>();
    return addComponent<T>(std::forward<TArgs>(args)...);
  }

  template <typename T> void removeComponentIfExists() {
    if (this->is_missing<T>())
      return;
    return removeComponent<T>();
  }

  template <typename T, typename... Args>
  T *toggleComponent(bool on, Args &&...args) {
    if (!on) {
      removeComponentIfExists<T>();
      return nullptr;
    }
    if constexpr (std::is_constructible_v<T, Args &&...>) {
      return &addComponentIfMissing<T>(std::forward<Args>(args)...);
    } else {
      return has<T>() ? &get<T>() : nullptr;
    }
  }

  template <typename A> void addAll() { addComponent<A>(); }

  template <typename A, typename B, typename... Rest> void addAll() {
    addComponent<A>();
    addAll<B, Rest...>();
  }

  template <typename T> void warnIfMissingComponent() const {
#if defined(AFTER_HOURS_DEBUG)
    warn_missing_id(components::get_type_id<T>(), type_name<T>());
#endif
  }

  template <typename T> [[nodiscard]] T &get_with_child() {
#if defined(AFTER_HOURS_DEBUG)
    log_child_fetch(components::get_type_id<T>(), type_name<T>());
#endif
    for (size_t i = componentSet.next_set(0); i < max_num_components;
         i = componentSet.next_set(i + 1)) {
      if (child_of<T>(componentArray[i].get())) {
        return static_cast<T &>(*componentArray[i]);
      }
    }
    warnIfMissingComponent<T>();
    return get<T>();
  }

  template <typename T> [[nodiscard]] const T &get_with_child() const {
#if defined(AFTER_HOURS_DEBUG)
    log_child_fetch(components::get_type_id<T>(), type_name<T>());
#endif
    for (size_t i = componentSet.next_set(0); i < max_num_components;
         i = componentSet.next_set(i + 1)) {
      if (child_of<T>(componentArray[i].get())) {
        return static_cast<const T &>(*componentArray[i]);
      }
    }
    return get<T>();
  }

  template <typename T> [[nodiscard]] T &get() {
    warnIfMissingComponent<T>();
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wreturn-stack-address"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wreturn-local-addr"
#endif
    return static_cast<T &>(*get_id(components::get_type_id<T>()));
  }

  template <typename T> [[nodiscard]] const T &get() const {
    warnIfMissingComponent<T>();

    return static_cast<const T &>(*get_id(components::get_type_id<T>()));
#ifdef __clang__
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
  }

  // The fallback is the caller's, not T's default member initializer: two
  // callers can want different values for the same missing component.
  template <typename T, typename Value>
  [[nodiscard]] Value get_or_default(Value T::*member,
                                     const Value &fallback) const {
    if (!has<T>()) {
      return fallback;
    }
    return get<T>().*member;
  }

  void enableTag(const TagId tag_id) {
    if (tag_id >= AFTER_HOURS_MAX_ENTITY_TAGS)
      return;
    tags.set(tag_id);
  }

  template <typename TEnum, std::enable_if_t<std::is_enum_v<TEnum>, int> = 0>
  void enableTag(const TEnum tag_enum) {
    enableTag(static_cast<TagId>(tag_enum));
  }

  void disableTag(const TagId tag_id) {
    if (tag_id >= AFTER_HOURS_MAX_ENTITY_TAGS)
      return;
    tags.reset(tag_id);
  }

  template <typename TEnum, std::enable_if_t<std::is_enum_v<TEnum>, int> = 0>
  void disableTag(const TEnum tag_enum) {
    disableTag(static_cast<TagId>(tag_enum));
  }

  void setTag(const TagId tag_id, bool enabled) {
    if (enabled) {
      enableTag(tag_id);
    } else {
      disableTag(tag_id);
    }
  }

  template <typename TEnum, std::enable_if_t<std::is_enum_v<TEnum>, int> = 0>
  void setTag(const TEnum tag_enum, bool enabled) {
    setTag(static_cast<TagId>(tag_enum), enabled);
  }

  void toggleTag(const TagId tag_id, bool on) { setTag(tag_id, on); }

  template <typename TEnum, std::enable_if_t<std::is_enum_v<TEnum>, int> = 0>
  void toggleTag(const TEnum tag_enum, bool on) {
    toggleTag(static_cast<TagId>(tag_enum), on);
  }

  [[nodiscard]] bool hasTag(const TagId tag_id) const {
    if (tag_id >= AFTER_HOURS_MAX_ENTITY_TAGS)
      return false;
    return tags.test(tag_id);
  }

  template <typename TEnum, std::enable_if_t<std::is_enum_v<TEnum>, int> = 0>
  [[nodiscard]] bool hasTag(const TEnum tag_enum) const {
    return hasTag(static_cast<TagId>(tag_enum));
  }

  [[nodiscard]] bool hasAllTags(const TagBitset &mask) const {
    return (tags & mask) == mask;
  }

  [[nodiscard]] bool hasAnyTag(const TagBitset &mask) const {
    return (tags & mask).any();
  }

  [[nodiscard]] bool hasNoTags(const TagBitset &mask) const {
    return (tags & mask).none();
  }

#if defined(AFTER_HOURS_DEBUG)
 private:
  // The debug traces, once. These used to be expanded into every component
  // type that was ever checked, fetched, added, or removed, format machinery
  // and all; a name is all that ever differed.
  bool has_id_logged(const ComponentID component_id,
                     std::string_view name) const {
    const bool result = has_id(component_id);
    log_trace("checking component {} {} on entity {}", component_id, name,
              id);
    log_component_set();
    log_trace("and the result was {}", result);
    return result;
  }

  void log_component_set() const {
    log_trace("your set is now {}", componentSet.to_string());
  }

  void log_child_check(const ComponentID component_id,
                       std::string_view name) const {
    log_trace("checking for child components {} {} on entity {}",
              component_id, name, id);
  }

  void log_child_fetch(const ComponentID component_id,
                       std::string_view name) const {
    log_trace("fetching for child components {} {} on entity {}",
              component_id, name, id);
  }

  bool note_removing_id(const ComponentID component_id,
                        std::string_view name) const {
    log_trace("removing component_id:{} {} to entity_id: {}", component_id,
              name, id);
    if (has_id_logged(component_id, name))
      return true;
    log_error("trying to remove but this entity {} doesnt have the "
              "component attached {} {}",
              id, component_id, name);
    return false;
  }

  void note_adding_id(const ComponentID component_id,
                      std::string_view name) const {
    log_trace("adding component_id:{} {} to entity_id: {}", component_id,
              name, id);
    if (!has_id_logged(component_id, name))
      return;
    log_warn("This entity {} already has this component attached id: "
             "{}, "
             "component {}",
             id, component_id, name);
    VALIDATE(false, "duplicate component");
  }

  void warn_missing_id(const ComponentID component_id,
                       std::string_view name) const {
    if (has_id_logged(component_id, name))
      return;
    log_warn("This entity {} is missing id: {}, "
             "component {}",
             id, component_id, name);
  }
#endif
};

using RefEntity = std::reference_wrapper<Entity>;
using OptEntityType = std::optional<std::reference_wrapper<Entity>>;

struct OptEntity {
  OptEntityType data;

  OptEntity() {}
  OptEntity(const OptEntityType opt_e) : data(opt_e) {}
  OptEntity(const RefEntity _e) : data(_e) {}
  OptEntity(Entity &_e) : data(_e) {}

  bool has_value() const { return data.has_value(); }
  bool valid() const { return has_value(); }

  Entity *value() { return &(data.value().get()); }
  Entity *operator*() { return value(); }
  Entity *operator->() { return value(); }

  const Entity *value() const { return &(data.value().get()); }
  const Entity *operator*() const { return value(); }
  const Entity *operator->() const { return value(); }

  Entity &asE() { return data.value(); }
  const Entity &asE() const { return data.value(); }

  operator RefEntity() { return data.value(); }
  operator RefEntity() const { return data.value(); }
  operator bool() const { return valid(); }
};

// Treat ECS reference wrappers as "pointer-like" for pointer-free snapshot
// APIs.
template <> struct is_pointer_like<RefEntity> : std::true_type {};
template <> struct is_pointer_like<OptEntity> : std::true_type {};
} // namespace afterhours
