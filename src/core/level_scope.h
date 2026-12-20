#pragma once

// Ordered cleanup for a level switch inside one state.
//
// app_states covers entering and leaving a state, shutdown() deletes
// everything before the backend dies, and reset_for_new_session() clears
// the collection. None of those is a level switch, where the game stays
// in Playing and only the world changes. That switch has an order the
// game can't get wrong safely: GPU data and caches have to go while the
// entities they were built from still exist, borrowed references have
// to clear next, and only then may the level's entities die.
//
// A LevelScope is one load of one level. It owns that load's callbacks,
// and the collections it tracks stamp every entity they create while
// it's active, so entities spawned during play belong to the level just
// as much as the ones the loader made.
//
//   LevelScope park{"park", world, ui};
//   park.activate();
//   load_park();                       // entities in either collection
//   park.on_release_resources([] { unload_terrain_gpu(); });
//   park.on_clear_references([] { collidable_grid::reset(); });
//   ...
//   park.unload();                     // resources, references, entities
//
// Register each callback where the thing it releases is built, rather
// than listing every cache again in one teardown function. A load that
// stops halfway has registered exactly what it finished building, so
// cancel() cleans up the partial world without knowing how far it got.
//
// Loading Park again means a new LevelScope with a new id. The old
// scope has already spent its callbacks and dropped its collections, so
// there's nothing left that could fire twice, and app-owned entities
// were never stamped in the first place.

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "../exception_policy.h"
#include "entity_helper.h"

namespace afterhours {

struct LevelScope {
  using Callback = std::function<void()>;

  struct UnloadResult {
    // False when the scope had already unloaded. Nothing ran, and the
    // counts stay at zero rather than repeating the first unload's.
    bool ran = false;
    std::size_t release_callbacks = 0;
    std::size_t reference_callbacks = 0;
    // Callbacks that threw. Cleanup carries on past them, because one
    // cache failing to clear shouldn't leak the rest of the level.
    std::size_t callback_failures = 0;
    std::size_t entities_destroyed = 0;
  };

  // Track the default collection as it stands right now. A scope that
  // needs the UI collection too -- or any other split -- names them all
  // through the constructor below, because the library shouldn't guess
  // which collections hold the world.
  explicit LevelScope(std::string name = {})
      : name_(std::move(name)), id_(next_id()) {
    track(EntityHelper::get_default_collection());
  }

  template <typename... Collections>
  LevelScope(std::string name, EntityCollection &first, Collections &...rest)
      : name_(std::move(name)), id_(next_id()) {
    track(first);
    (track(rest), ...);
  }

  // Scopes carry identity, so they don't copy. Moving keeps the id the
  // collections already stamped entities with, and leaves the source
  // spent rather than half-alive.
  LevelScope(const LevelScope &) = delete;
  LevelScope &operator=(const LevelScope &) = delete;
  LevelScope &operator=(LevelScope &&) = delete;
  LevelScope(LevelScope &&other) noexcept
      : name_(std::move(other.name_)),
        id_(other.id_),
        state_(other.state_),
        active_(other.active_),
        collections_(std::move(other.collections_)),
        release_callbacks_(std::move(other.release_callbacks_)),
        reference_callbacks_(std::move(other.reference_callbacks_)) {
    other.id_ = NO_LEVEL_SCOPE;
    other.state_ = State::Unloaded;
    other.active_ = false;
    other.collections_.clear();
  }

  // Destruction deliberately runs no callbacks and destroys no
  // entities. shutdown() deletes entities before the graphics backend
  // dies, and a scope member destroyed after that would otherwise call
  // GPU release code into a backend that no longer exists. All the
  // destructor owes anyone is taking itself off the collections'
  // stacks, so new entities don't join a load whose scope is gone.
  ~LevelScope() {
    if (state_ != State::Open)
      return;
    if (!release_callbacks_.empty() || !reference_callbacks_.empty()) {
      log_warn("LevelScope '{}' destroyed without unload(); its cleanup "
               "callbacks did not run",
               name_);
    }
    deactivate_collections();
  }

  [[nodiscard]] const std::string &name() const { return name_; }
  [[nodiscard]] LevelScopeId id() const { return id_; }
  [[nodiscard]] bool unloaded() const { return state_ == State::Unloaded; }

  // Make this load current on every tracked collection. Entities they
  // create from now on belong to it, whether the loader, a spawner, or
  // gameplay makes them, and they keep belonging to it until unload.
  // Activating a second scope over this one doesn't end this one: the
  // collections keep a stack, so cancelling the inner load puts this
  // level back on top with its callbacks and entities untouched.
  bool activate() {
    if (state_ != State::Open)
      return false;
    for (EntityCollection *collection : collections_)
      collection->activate_level_scope(id_);
    active_ = true;
    return true;
  }

  // Stop taking new entities without ending the load. Whatever was
  // underneath becomes current again; this scope's entities and
  // callbacks stay exactly where they were, ready for activate() or
  // unload() later.
  void deactivate() {
    deactivate_collections();
    active_ = false;
  }

  // Add a collection to the ones this load stamps and sweeps. Tracking
  // one mid-load is fine -- it joins the stack immediately if the scope
  // is active -- but entities it created earlier keep whatever stamp
  // they already had, so adopt() is the tool for those. Returns false
  // once cleanup has started, when a new collection couldn't be swept
  // in phase order anymore.
  bool track(EntityCollection &collection) {
    if (state_ != State::Open)
      return false;
    if (std::find(collections_.begin(), collections_.end(), &collection) !=
        collections_.end()) {
      return true;
    }
    collections_.push_back(&collection);
    if (active_)
      collection.activate_level_scope(id_);
    return true;
  }

  // Phase one: release GPU data, caches, and sounds while every
  // level entity still exists, because unload code usually iterates
  // those entities to find what it has to free.
  bool on_release_resources(Callback callback) {
    return add_callback(release_callbacks_, std::move(callback));
  }

  // Phase two: clear grids, indexes, and pointers borrowed from the
  // level, after the resources they pointed into are gone and before
  // the entities they point at die.
  bool on_clear_references(Callback callback) {
    return add_callback(reference_callbacks_, std::move(callback));
  }

  // Claim an entity the collections didn't stamp for this load, such as
  // one created before activate() or in a collection tracked late. The
  // entity has to live in a tracked collection for cleanup to find it,
  // and a permanent entity stays app-owned whatever stamp it carries.
  bool adopt(Entity &entity) {
    if (state_ != State::Open)
      return false;
    entity.level_scope_id = id_;
    return true;
  }

  // Hand an entity back to the app so this switch leaves it alone.
  // False when the entity wasn't this load's to release.
  bool release(Entity &entity) {
    if (entity.level_scope_id != id_ || id_ == NO_LEVEL_SCOPE)
      return false;
    entity.level_scope_id = NO_LEVEL_SCOPE;
    return true;
  }

  // Entities cleanup would destroy right now, across every tracked
  // collection and both of their lists.
  [[nodiscard]] std::size_t entity_count() const {
    std::size_t count = 0;
    for (const EntityCollection *collection : collections_)
      count += collection->count_level_scope_entities(id_);
    return count;
  }

  // Run the phases in order and spend the scope.
  //
  // Call this at a frame boundary, the same place the hand-written
  // teardowns already run. Cleanup merges pending entities first, so a
  // load cancelled halfway is fully visible to release callbacks that
  // iterate the collection, and it deactivates the scope before any
  // callback runs, so anything a callback creates belongs to the level
  // underneath rather than dying with this one.
  //
  // Callbacks run newest first inside each phase. Later loads borrow
  // from earlier caches, so they have to let go first, which is the
  // order destructors taught everyone to expect. A callback that
  // throws is counted and skipped, registering more cleanup from one
  // is refused, and calling unload() again -- recursively or much
  // later -- runs nothing.
  UnloadResult unload() {
    if (state_ != State::Open)
      return {};
    state_ = State::Unloading;

    deactivate_collections();
    active_ = false;
    for (EntityCollection *collection : collections_)
      collection->merge_entity_arrays();

    UnloadResult result;
    result.ran = true;
    run_phase(std::exchange(release_callbacks_, {}),
              result.release_callbacks, result.callback_failures,
              "release resources");
    run_phase(std::exchange(reference_callbacks_, {}),
              result.reference_callbacks, result.callback_failures,
              "clear references");
    for (EntityCollection *collection : collections_)
      result.entities_destroyed +=
          collection->destroy_level_scope_entities(id_);

    collections_.clear();
    state_ = State::Unloaded;
    return result;
  }

  // Abandon a load that didn't finish. The phases are identical --
  // whatever got built still needs releasing in order -- the separate
  // name just keeps the call site honest about why it's happening.
  UnloadResult cancel() { return unload(); }

private:
  enum class State { Open, Unloading, Unloaded };

  static LevelScopeId next_id() {
    static std::atomic<LevelScopeId> counter{NO_LEVEL_SCOPE};
    LevelScopeId id = counter.fetch_add(1, std::memory_order_relaxed) + 1;
    // Honour the zero reservation even after a wrap nobody will reach.
    if (id == NO_LEVEL_SCOPE)
      id = counter.fetch_add(1, std::memory_order_relaxed) + 1;
    return id;
  }

  bool add_callback(std::vector<Callback> &phase, Callback callback) {
    if (state_ != State::Open || !callback)
      return false;
    phase.push_back(std::move(callback));
    return true;
  }

  void deactivate_collections() {
    for (EntityCollection *collection : collections_)
      collection->deactivate_level_scope(id_);
  }

  void run_phase(std::vector<Callback> callbacks, std::size_t &attempted,
                 std::size_t &failures, const char *phase) {
    for (auto it = callbacks.rbegin(); it != callbacks.rend(); ++it) {
      ++attempted;
#if AFTER_HOURS_EXCEPTIONS
      try {
        (*it)();
      } catch (const std::exception &error) {
        ++failures;
        log_error("LevelScope '{}' {} callback threw: {}", name_, phase,
                  error.what());
      } catch (...) {
        ++failures;
        log_error("LevelScope '{}' {} callback threw", name_, phase);
      }
#else
      // A callback in this profile cannot throw, so there is no failure
      // to count and cleanup still runs in order.
      (void)failures;
      (void)phase;
      (*it)();
#endif
    }
  }

  std::string name_;
  LevelScopeId id_ = NO_LEVEL_SCOPE;
  State state_ = State::Open;
  bool active_ = false;
  // Tracked collections have to outlive the scope, or at least outlive
  // its unload(): cleanup drops the pointers afterwards, so a spent
  // scope never touches a dead collection.
  std::vector<EntityCollection *> collections_;
  std::vector<Callback> release_callbacks_;
  std::vector<Callback> reference_callbacks_;
};

} // namespace afterhours
