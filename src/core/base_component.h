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
  // A component is named game state, so it has to be a class type. That is
  // the whole requirement: inheriting BaseComponent is now optional (see
  // the note below), while an int or an enum stays out because two of them
  // on one entity would have no way to tell each other apart.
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

// ---------------------------------------------------------------------------
// Plain components
//
// A component does not have to inherit BaseComponent, and the header that
// defines it does not have to include afterhours at all:
//
//   // rules.h -- no afterhours include, compiles on its own
//   struct Run { int stones = 0; float elapsed = 0.f; };
//   inline void advance(Run &run, float dt) { run.elapsed += dt; }
//
//   // game.cpp -- the same struct, now ECS state
//   entity.addComponent<Run>();
//   struct Advance : System<Run> { ... };
//
// That split is what rockbottom asked for: its Run inherited BaseComponent,
// so game.h pulled in ah.h and the rules could not compile without the
// library even though only one system needed it. Opt-in? No. There is no
// registration macro or trait to remember, because System<...> already
// treats its pack as components plus tags:: and Not<> wrappers, and a
// trait would have made addComponent<T> work in places where System<T>
// silently did not.
//
// How it works, and what that still costs. Storage did not change shape:
// Entity::componentArray is still an array of unique_ptr<BaseComponent>,
// one heap allocation and one vtable per component, exactly as before. A
// component that derives from BaseComponent is stored as itself. Anything
// else is stored inside the internal box below, and Entity::get<T> hands
// back the struct inside it, so the box is not something a game names,
// casts to, or can take a dependency on. This buys the source-level split
// and nothing about layout: there is no dense or struct-of-arrays storage
// here, and a game that wants cache-friendly plain state still wants its
// own arrays.
//
// The remaining coupling, named exactly:
//
//   * Derived-child discovery is a BaseComponent feature. has_child_of<T>,
//     get_with_child<T>, and a system with include_derived_children find a
//     subclass stored under its own id by asking the stored object what it
//     is. A boxed plain struct cannot answer that, so for a plain T those
//     calls mean the exact type and nothing else. A plain Derived : Run
//     added as Derived is not found by has_child_of<Run>. Lite #617 replaces
//     the dynamic_cast with declared ancestry; if plain hierarchies ever
//     matter, that declaration is where they would join, not here.
//   * componentArray is public, and code that reaches into it directly
//     sees the box for a plain component rather than the struct. Every
//     library path goes through get<T>, and no library code does this.
//   * A non-tag class in a System<...> pack is now a component requirement
//     where it used to be silently dropped from the pack. Tags and Not<>
//     keep their meanings, and scalars and enums stay out. A game that was
//     passing a config struct to System<> and relying on it being ignored
//     will now match no entities until it removes it -- that pack entry was
//     already a bug, but it was a quiet one.
//
// Existing BaseComponent games need no changes: same ids in the same
// order of first use, same storage, same child discovery.
namespace components::internal {
// The box. Deliberately in internal and deliberately unnamed in the public
// API, so no game can spell it and the library can change storage later.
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

template <typename T> T &component_ref(BaseComponent &stored) {
  if constexpr (stored_boxed_v<T>) {
    return static_cast<BoxedComponent<T> &>(stored).value;
  } else {
    return static_cast<T &>(stored);
  }
}

template <typename T> const T &component_ref(const BaseComponent &stored) {
  if constexpr (stored_boxed_v<T>) {
    return static_cast<const BoxedComponent<T> &>(stored).value;
  } else {
    return static_cast<const T &>(stored);
  }
}
} // namespace components::internal
} // namespace afterhours
