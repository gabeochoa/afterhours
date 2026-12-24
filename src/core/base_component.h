#pragma once

#include <memory>
#include <utility>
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

} // namespace internal

template <typename T> inline ComponentID get_type_id() noexcept {
  static_assert(std::is_class_v<T>,
                "a component must be a struct or class; wrap a scalar in "
                "one so the type says what the state is");
  static ComponentID typeID{internal::get_unique_id()};
  return typeID;
}
} // namespace components

struct BaseComponent {
  BaseComponent() {}
  BaseComponent(BaseComponent &&) = default;
  virtual ~BaseComponent() {}
};

// Plain structs are boxed; derived-child discovery stays BaseComponent-only.
namespace components::internal {
template <typename T> struct BoxedComponent final : BaseComponent {
  T value;
  template <typename... Args>
  explicit BoxedComponent(Args &&...args)
      : value(std::forward<Args>(args)...) {}
};

template <typename T>
inline constexpr bool stored_boxed_v = !std::is_base_of_v<BaseComponent, T>;

template <typename T, typename... Args>
std::unique_ptr<BaseComponent> make_component(Args &&...args) {
  if constexpr (stored_boxed_v<T>) {
    return std::make_unique<BoxedComponent<T>>(std::forward<Args>(args)...);
  } else {
    return std::make_unique<T>(std::forward<Args>(args)...);
  }
}

template <typename T, typename Stored> auto &component_ref(Stored &stored) {
  if constexpr (stored_boxed_v<T>)
    return static_cast<std::conditional_t<std::is_const_v<Stored>,
                                          const BoxedComponent<T>,
                                          BoxedComponent<T>> &>(stored)
        .value;
  else
    return static_cast<std::conditional_t<std::is_const_v<Stored>, const T, T> &>(
        stored);
}
} // namespace components::internal
} // namespace afterhours
