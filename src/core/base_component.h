#pragma once

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string_view>
#include <type_traits>
#include <vector>

#include "../logging.h"
#include "../config.h"
#include "../type_name.h"

namespace afterhours {

struct BaseComponent;

constexpr size_t max_num_components = AFTER_HOURS_MAX_COMPONENTS;
static_assert(max_num_components > 0,
              "AFTER_HOURS_MAX_COMPONENTS must leave room for at least one "
              "component type");

using ComponentID = size_t;

namespace components {
namespace internal {
// No id is safe to return on overflow, so abort; stderr survives lean logging.
inline ComponentID get_unique_id(std::string_view type) noexcept {
  static std::atomic<ComponentID> next_id{0};
  const ComponentID id = next_id.fetch_add(1, std::memory_order_relaxed);
  if (id >= max_num_components) {
    std::fprintf(stderr,
                 "[ERROR] afterhours: no component id left for %.*s -- all "
                 "%zu ids are taken. Raise AFTER_HOURS_MAX_COMPONENTS for "
                 "the whole build.\n",
                 static_cast<int>(type.size()), type.data(),
                 max_num_components);
    std::fflush(stderr);
    std::abort();
  }
  return id;
}

} // namespace internal

template <typename T> inline ComponentID get_type_id() noexcept {
  static_assert(std::is_base_of<BaseComponent, T>::value,
                "T must inherit from BaseComponent");
  static ComponentID typeID{internal::get_unique_id(type_name<T>())};
  return typeID;
}
} // namespace components

struct BaseComponent {
  BaseComponent() {}
  BaseComponent(BaseComponent &&) = default;
  virtual ~BaseComponent() {}
};
} // namespace afterhours
