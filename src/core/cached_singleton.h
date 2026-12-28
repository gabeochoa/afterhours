#pragma once

#include "entity_helper.h"

#include <source_location>

namespace afterhours {

// Caches a singleton's EntityHandle so repeated fetches skip the singletonMap
// lookup (two unordered_map probes + has/get per call). get() revalidates by
// generation and refetches on mismatch; the component pointer is re-derived
// each call so removal/re-add on the same entity stays safe.
template <typename T> struct CachedSingleton {
  mutable EntityHandle handle{EntityHandle::invalid()};

  [[nodiscard]] T *get(const std::source_location location =
                           std::source_location::current()) {
    Entity *e = lookup(location);
    return e ? &e->get<T>() : nullptr;
  }

  [[nodiscard]] const T *get(const std::source_location location =
                                 std::source_location::current()) const {
    const Entity *e = lookup(location);
    return e ? &e->get<T>() : nullptr;
  }

  void reset() { handle = EntityHandle::invalid(); }
  [[nodiscard]] bool valid() const { return handle.is_valid(); }

private:
  // handle is mutable and the entity isn't a member, so one lookup serves both.
  Entity *lookup(const std::source_location location) const {
    if (handle.is_valid()) {
      OptEntity e = EntityHelper::resolve(handle);
      if (e && e->has<T>())
        return &e.asE();
      handle = EntityHandle::invalid();
    }
    RefEntity ent = EntityHelper::get_singleton<T>(location);
    if (!ent.get().has<T>())
      return nullptr;
    const EntityHandle h = EntityHelper::handle_for(ent.get());
    if (h.is_valid())
      handle = h;
    return &ent.get();
  }
};

} // namespace afterhours
