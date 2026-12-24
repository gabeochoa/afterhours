#pragma once

#include <array>
#include <memory>
#include <type_traits>
#include <vector>

#include "../logging.h"
#include "../config.h"
#include "../type_name.h"

namespace afterhours {

struct BaseComponent;

constexpr size_t max_num_components = AFTER_HOURS_MAX_COMPONENTS;

using ComponentID = size_t;

namespace components {
namespace internal {
inline ComponentID get_unique_id() noexcept {
  static ComponentID lastID{0};
  if (lastID >= max_num_components) {
    log_error("You are trying to add a new component but you have used up all "
              "the space allocated (max: {}), increase "
              "AFTER_HOURS_MAX_COMPONENTS",
              max_num_components);
    return max_num_components - 1;
  }
  return lastID++;
}

inline std::array<bool, max_num_components> &destroy_on_cleanup_table() {
  static std::array<bool, max_num_components> table{};
  return table;
}
inline bool &any_destroy_on_cleanup() {
  static bool any = false;
  return any;
}
} // namespace internal

// `static constexpr bool destroy_on_cleanup = true;` in a component asks
// cleanup() to run its destructor then; an inherited true can be reset false.
template <typename T, typename = void>
struct destroys_on_cleanup : std::false_type {};
template <typename T>
struct destroys_on_cleanup<
    T, std::void_t<decltype(T::destroy_on_cleanup)>>
    : std::bool_constant<T::destroy_on_cleanup> {};

template <typename T> inline ComponentID get_type_id() noexcept {
  static_assert(std::is_base_of<BaseComponent, T>::value,
                "T must inherit from BaseComponent");
  static const ComponentID typeID = [] {
    const ComponentID id = internal::get_unique_id();
    if constexpr (destroys_on_cleanup<T>::value) {
      internal::destroy_on_cleanup_table()[id] = true;
      internal::any_destroy_on_cleanup() = true;
    }
    return id;
  }();
  return typeID;
}
} // namespace components

struct BaseComponent {
  BaseComponent() {}
  BaseComponent(BaseComponent &&) = default;
  virtual ~BaseComponent() {}
};
} // namespace afterhours
