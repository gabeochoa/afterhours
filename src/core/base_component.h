#pragma once

#include <array>
#include <memory>
#include <type_traits>
#include <vector>

#include "../logging.h"
#include "../config.h"
#include "../type_name.h"
#include "../type_token.h"

namespace afterhours {

struct BaseComponent;

constexpr size_t max_num_components = AFTER_HOURS_MAX_COMPONENTS;

using ComponentID = size_t;

// Declared component ancestry, because C++ cannot enumerate a type's
// bases and dynamic_cast was the only thing asking. A component that
// derives from another component says so next to its definition, before
// anything adds or queries it:
//
//   struct MyDropdown : ui::HasDropdownState { ... };
//   template <> struct afterhours::component_base<MyDropdown> {
//     using type = ui::HasDropdownState;
//   };
//
// A trait rather than a nested alias, because an alias is inherited: an
// undeclared type deriving from HasDropdownState would quietly claim
// HasCheckboxState as its base and be missed by half the queries. This
// declaration is what has_child_of, get_with_child, and a system with
// include_derived_children walk. Without it the component is still found
// by its exact type and by nothing else, in every profile: one path, so a
// missing declaration shows up in the build you develop in rather than
// only in the no-RTTI one. One chain, because a component with two
// component bases already has two BaseComponent subobjects. The declared
// type must really be a base, which get_type_id checks.
template <typename T> struct component_base {
  using type = void;
};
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

// The exact token per component id, and a chain function only for the
// types that declared a base. Most components derive from nothing but
// BaseComponent, and giving each of them a function that says so cost
// more object than the RTTI it replaced. Tokens rather than component
// ids for the bases, so declaring ancestry does not spend ids on
// intermediate types nobody adds or queries, and does not move the ids
// of everything registered after it.
struct Ancestry {
  TypeToken exact = nullptr;
  bool (*is_a)(TypeToken) = nullptr;
};
inline std::array<Ancestry, max_num_components> ANCESTRY{};

template <typename T> bool is_a(TypeToken token) noexcept {
  using Base = typename component_base<T>::type;
  static_assert(std::is_void_v<Base> ||
                    (std::is_base_of_v<Base, T> && !std::is_same_v<Base, T> &&
                     std::is_base_of_v<BaseComponent, Base>),
                "component_base must name a component this type "
                "really derives from");
  if (token == type_token<T>() || token == type_token<BaseComponent>())
    return true;
  if constexpr (!std::is_void_v<Base>)
    return is_a<Base>(token);
  else
    return false;
}

template <typename T> consteval bool (*ancestry_for())(TypeToken) {
  if constexpr (std::is_void_v<typename component_base<T>::type>)
    return nullptr;
  else
    return &is_a<T>;
}

// Registered with the id, so a slot can never be occupied before its
// ancestry is answerable. The overflow clamp in get_unique_id hands the
// last id out again; keeping the first answer at least leaves the
// component that legitimately holds it working.
inline ComponentID register_component(TypeToken exact,
                                      bool (*is_a)(TypeToken)) noexcept {
  const ComponentID id = get_unique_id();
  if (!ANCESTRY[id].exact)
    ANCESTRY[id] = {exact, is_a};
  return id;
}
} // namespace internal

template <typename T> inline ComponentID get_type_id() noexcept {
  static_assert(std::is_base_of<BaseComponent, T>::value,
                "T must inherit from BaseComponent");
  static ComponentID typeID{internal::register_component(
      type_token<T>(), internal::ancestry_for<T>())};
  return typeID;
}

// Is the component stored under this exact id a T, by declaration?
template <typename T>
inline bool component_is_a(ComponentID id) noexcept {
  if (id >= max_num_components)
    return false;
  const internal::Ancestry &ancestry = internal::ANCESTRY[id];
  return ancestry.exact &&
         (ancestry.exact == type_token<T>() ||
          type_token<T>() == type_token<BaseComponent>() ||
          (ancestry.is_a && ancestry.is_a(type_token<T>())));
}
} // namespace components

struct BaseComponent {
  BaseComponent() {}
  BaseComponent(BaseComponent &&) = default;
  virtual ~BaseComponent() {}
};
} // namespace afterhours
