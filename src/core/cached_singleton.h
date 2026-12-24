#pragma once

#include <cstdlib>

#include "../type_name.h"
#include "entity_helper.h"

namespace afterhours {

// Caches a singleton's EntityHandle so repeated fetches skip the singletonMap
// lookup (two unordered_map probes + has/get per call). get() revalidates by
// generation and refetches on mismatch; the component pointer is re-derived
// each call so removal/re-add on the same entity stays safe.
template <typename T> struct CachedSingleton {
  mutable EntityHandle handle{EntityHandle::invalid()};

  [[nodiscard]] T *get() {
    Entity *e = lookup();
    return e ? &e->get<T>() : nullptr;
  }

  [[nodiscard]] const T *get() const {
    const Entity *e = lookup_const();
    return e ? &e->get<T>() : nullptr;
  }

  // The cache is mutable but the component comes back const, which is no
  // use to render code that legitimately writes singleton state (a camera
  // shake, a frame counter). This is that escape, spelled out at the call
  // site instead of hidden in a const_cast.
  [[nodiscard]] T *get_mutable() const {
    const Entity *e = lookup_const();
    return e ? &const_cast<Entity *>(e)->get<T>() : nullptr;
  }

  // get() answers null, which suits an optional singleton and hides a
  // missing required one behind a null check nobody wrote. These abort
  // with the type's name, like get_singleton_cmp_enforce.
  [[nodiscard]] T &enforce() {
    if (T *p = get())
      return *p;
    log_error("CachedSingleton::enforce: Missing required singleton {}",
              type_name<T>());
    std::abort();
  }

  [[nodiscard]] const T &enforce() const {
    if (const T *p = get())
      return *p;
    log_error("CachedSingleton::enforce: Missing required singleton {}",
              type_name<T>());
    std::abort();
  }

  void reset() { handle = EntityHandle::invalid(); }
  [[nodiscard]] bool valid() const { return handle.is_valid(); }

private:
  Entity *lookup() {
    if (handle.is_valid()) {
      OptEntity e = EntityHelper::resolve(handle);
      if (e && e->has<T>())
        return &e.asE();
      handle = EntityHandle::invalid();
    }
    RefEntity ent = EntityHelper::get_singleton<T>();
    if (!ent.get().has<T>())
      return nullptr;
    const EntityHandle h = EntityHelper::handle_for(ent.get());
    if (h.is_valid())
      handle = h;
    return &ent.get();
  }

  const Entity *lookup_const() const {
    if (handle.is_valid()) {
      OptEntity e = EntityHelper::resolve(handle);
      if (e && e->has<T>())
        return &e.asE();
      handle = EntityHandle::invalid();
    }
    RefEntity ent = EntityHelper::get_singleton<T>();
    if (!ent.get().has<T>())
      return nullptr;
    const EntityHandle h = EntityHelper::handle_for(ent.get());
    if (h.is_valid())
      handle = h;
    return &ent.get();
  }
};

} // namespace afterhours
