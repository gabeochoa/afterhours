#pragma once

#include <algorithm>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#ifdef AFTER_HOURS_ENTITY_ALLOC_DEBUG
#include "../debug_allocator.h"
#endif
#include "../singleton.h"
#include "entity.h"

// Include entity_collection.h first so EntityCollection is fully defined
#include "entity_collection.h"

namespace afterhours {
using EntityType = std::shared_ptr<Entity>;

#ifdef AFTER_HOURS_ENTITY_ALLOC_DEBUG
using EntityAllocator = developer::DebugAllocator<EntityType>;
#else
using EntityAllocator = std::allocator<EntityType>;
#endif

using Entities = std::vector<EntityType, EntityAllocator>;
using RefEntities = std::vector<RefEntity>;

SINGLETON_FWD(EntityHelper)
struct EntityHelper {
  SINGLETON(EntityHelper)

  // Default collection for backward compatibility
  EntityCollection default_collection;

  enum ForEachFlow {
    NormalFlow = 0,
    Continue = 1,
    Break = 2,
  };

  // Get the thread-local default collection pointer
  // Returns a reference to the thread-local pointer (nullptr if not set)
  static EntityCollection *&get_thread_default_collection_ptr() {
    // Use function-local static thread_local for C++11 compatibility
    thread_local static EntityCollection *thread_default_collection = nullptr;
    return thread_default_collection;
  }

  // Register a collection as the default for the current thread
  // Pass nullptr to unregister and fall back to the singleton's default
  static void set_default_collection(EntityCollection *collection) {
    get_thread_default_collection_ptr() = collection;
  }

  // RAII binding for the thread-local default collection.
  //
  // Everything built or called inside the scope sees this collection as the
  // default -- including game code in an immediate-mode button's `if`.
  // That is the hazard in pharmasea mig-M10: a UI hosted in its own
  // collection, a Start button calling Server::start() inline, and
  // EntityHelper::delete_all_entities() deleting the UI's own singletons
  // instead of the game's. Side effects that belong to the world outside go
  // through EntityHelper::after_current_scope(), which runs them in this
  // destructor after the previous collection is back.
  struct ScopedCollection {
    explicit ScopedCollection(EntityCollection &collection)
        : previous(capture_previous()) {
      set_default_collection(&collection);
      stack().push_back(this);
    }
    static ScopedCollection use_default() {
      return ScopedCollection(DefaultTag{});
    }
    ~ScopedCollection() {
      auto &open = stack();
      open.erase(std::remove(open.begin(), open.end(), this), open.end());
      if (previous.has_value()) {
        set_default_collection(&previous->get());
      } else {
        set_default_collection(nullptr);
      }
      // After the restore, on purpose: these actions name the collection
      // outside. One throwing must not strand the rest or escape a
      // destructor.
      for (auto &action : after_exit) {
        if (!action)
          continue;
        try {
          action();
        } catch (const std::exception &e) {
          log_error("after_current_scope action threw: {}", e.what());
        } catch (...) {
          log_error("after_current_scope action threw");
        }
      }
    }
    ScopedCollection(const ScopedCollection &) = delete;
    ScopedCollection &operator=(const ScopedCollection &) = delete;
    ScopedCollection(ScopedCollection &&) = delete;
    ScopedCollection &operator=(ScopedCollection &&) = delete;

    static std::size_t depth() { return stack().size(); }

    // False when no scope is open and the action ran immediately.
    static bool after_current(std::function<void()> action) {
      if (stack().empty()) {
        if (action)
          action();
        return false;
      }
      stack().back()->after_exit.push_back(std::move(action));
      return true;
    }

   private:
    struct DefaultTag {};
    explicit ScopedCollection(DefaultTag) : previous(capture_previous()) {
      set_default_collection(nullptr);
      stack().push_back(this);
    }
    static std::vector<ScopedCollection *> &stack() {
      thread_local static std::vector<ScopedCollection *> open;
      return open;
    }
    static std::optional<std::reference_wrapper<EntityCollection>>
    capture_previous() {
      auto current = get_thread_default_collection_ptr();
      if (current == nullptr) {
        return std::nullopt;
      }
      return std::ref(*current);
    }

    std::optional<std::reference_wrapper<EntityCollection>> previous;
    std::vector<std::function<void()>> after_exit;
  };

  [[nodiscard]] static std::size_t scoped_collection_depth() {
    return ScopedCollection::depth();
  }

  // Run `action` once the innermost ScopedCollection has exited and the
  // collection outside it is the default again; immediately when no scope
  // is open. This is where a button's world-changing work belongs:
  //
  //   if (imm::button(ctx, mk(root), "Start"))
  //     EntityHelper::after_current_scope([] { Server::start(); });
  //
  // UIContext::defer() is a different promise -- next UI frame, still
  // inside whatever scope runs the UI -- and does not make this safe.
  static bool after_current_scope(std::function<void()> action) {
    return ScopedCollection::after_current(std::move(action));
  }

  // Get the default collection for the current thread
  // Returns the thread-local collection if registered, otherwise the
  // singleton's default
  static EntityCollection &get_default_collection() {
    EntityCollection *thread_collection = get_thread_default_collection_ptr();
    if (thread_collection != nullptr) {
      return *thread_collection;
    }
    return EntityHelper::get().default_collection;
  }

  // Static methods that delegate to default collection (backward
  // compatibility)
  static void reserve_temp_space() {
    get_default_collection().reserve_temp_space();
  }

  static Entities &get_temp() { return get_default_collection().get_temp(); }

  static Entities &get_entities_for_mod() {
    return get_default_collection().get_entities_for_mod();
  }

  static const Entities &get_entities() {
    return get_default_collection().get_entities();
  }

  // Static methods that delegate to default collection (backward
  // compatibility)
  static EntityHandle::Slot bump_gen(EntityHandle::Slot gen) {
    return EntityCollection::bump_gen(gen);
  }

  static EntityHandle::Slot alloc_slot_index() {
    return get_default_collection().alloc_slot_index();
  }

  static void ensure_id_mapping_size(const EntityID id) {
    get_default_collection().ensure_id_mapping_size(id);
  }

  static void assign_slot_to_entity(const EntityType &sp) {
    get_default_collection().assign_slot_to_entity(sp);
  }

  static void invalidate_entity_slot_if_any(const EntityType &sp) {
    get_default_collection().invalidate_entity_slot_if_any(sp);
  }

  static EntityHandle handle_for(const Entity &e) {
    return get_default_collection().handle_for(e);
  }

  static OptEntity resolve(const EntityHandle h) {
    return get_default_collection().resolve(h);
  }

  static RefEntities get_ref_entities() {
    RefEntities matching;
    const auto &ents = get_entities();
    matching.reserve(ents.size());
    for (const auto &e : ents) {
      if (!e)
        continue;
      matching.push_back(*e);
    }
    return matching;
  }

  static Entity &createEntity() {
    return get_default_collection().createEntity();
  }

  static Entity &createPermanentEntity() {
    return get_default_collection().createPermanentEntity();
  }

  static Entity &
  createEntityWithOptions(const EntityCollection::CreationOptions &options) {
    return get_default_collection().createEntityWithOptions(options);
  }

  static void merge_entity_arrays() {
    get_default_collection().merge_entity_arrays();
  }

  template <typename Component> static void registerSingleton(Entity &ent) {
    get_default_collection().registerSingleton<Component>(ent);
  }

  template <typename Component, typename... Args>
  static Component &add_singleton(Args &&...args) {
    return get_default_collection().add_singleton<Component>(
        std::forward<Args>(args)...);
  }

  template <typename Component> static RefEntity get_singleton() {
    return get_default_collection().get_singleton<Component>();
  }

  template <typename Component> static Component *get_singleton_cmp() {
    return get_default_collection().get_singleton_cmp<Component>();
  }

  template <typename Component>
  static const Component *get_singleton_cmp_const() {
    return get_default_collection().get_singleton_cmp_const<Component>();
  }

  template <typename... Components>
  static std::tuple<Components *...> get_unique() {
    return get_default_collection().get_unique<Components...>();
  }

  template <typename Component> static Component &get_singleton_cmp_enforce() {
    return get_default_collection().get_singleton_cmp_enforce<Component>();
  }

  template <typename Component> static bool has_singleton() {
    return get_default_collection().has_singleton<Component>();
  }

  static void markIDForCleanup(const int e_id) {
    get_default_collection().markIDForCleanup(e_id);
  }

  static void cleanup() { get_default_collection().cleanup(); }

  template <typename C, typename KeyFn> static void add_index(KeyFn key_fn) {
    get_default_collection().add_index<C>(std::move(key_fn));
  }

  template <typename C, typename Key>
  static const std::vector<EntityHandle> &indexed(const Key &key) {
    return get_default_collection().indexed<C, Key>(key);
  }

  static void invalidate_indexes() {
    get_default_collection().invalidate_indexes();
  }

  // The static teardown helpers name whatever collection is default right
  // now. Inside a scope that is usually a UI or plugin collection, and the
  // call that meant the game deletes its host instead. Say so once; a
  // caller who means the scoped collection can say that in the code by
  // calling the method on the collection itself.
  static void warn_if_scoped_teardown(const char *what) {
    static bool warned = false;
    if (warned || scoped_collection_depth() == 0)
      return;
    warned = true;
    log_warn("EntityHelper::{} inside a ScopedCollection: this acts on the "
             "scoped collection, not the one outside it. If that is not "
             "the intent, wrap it in EntityHelper::after_current_scope(); "
             "if it is, call it on the collection directly.",
             what);
  }

  static void delete_all_entities_NO_REALLY_I_MEAN_ALL() {
    warn_if_scoped_teardown("delete_all_entities_NO_REALLY_I_MEAN_ALL");
    get_default_collection().delete_all_entities_NO_REALLY_I_MEAN_ALL();
  }

  static void delete_all_entities(const bool include_permanent) {
    warn_if_scoped_teardown("delete_all_entities");
    get_default_collection().delete_all_entities(include_permanent);
  }

  static void reset_for_new_session() {
    warn_if_scoped_teardown("reset_for_new_session");
    get_default_collection().reset_for_new_session();
  }

  static std::uint64_t session_generation() {
    return get_default_collection().session_generation();
  }

  static void forEachEntity(const std::function<ForEachFlow(Entity &)> &cb) {
    for (const auto &e : get_entities()) {
      if (!e)
        continue;
      const auto fef = cb(*e);
      if (fef == 1)
        continue;
      if (fef == 2)
        break;
    }
  }

  static std::shared_ptr<Entity> getEntityAsSharedPtr(const Entity &entity) {
    return get_default_collection().getEntityAsSharedPtr(entity);
  }

  static std::shared_ptr<Entity> getEntityAsSharedPtr(const OptEntity entity) {
    if (!entity)
      return {};
    const Entity &e = entity.asE();
    return getEntityAsSharedPtr(e);
  }

  static OptEntity getEntityForID(const EntityID id) {
    return get_default_collection().getEntityForID(id);
  }

  static Entity &getEntityForIDEnforce(const EntityID id) {
    return get_default_collection().getEntityForIDEnforce(id);
  }
};

template <typename Component> bool has_singleton() {
  return EntityHelper::has_singleton<Component>();
}

template <typename Component> Component &get_singleton() {
  return EntityHelper::get_singleton_cmp_enforce<Component>();
}

} // namespace afterhours
