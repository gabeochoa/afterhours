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
// Hand out the next component id, or end the process saying which type
// ran out. There is no value this can return on overflow: every id
// under the limit already belongs to a live type, and the old code
// returned max-1, so the overflowing component and an innocent one
// shared a slot in every entity that held both.
//
// Abort is the honest mechanism here. get_type_id is noexcept, so a
// throw out of its function-local static would call terminate anyway,
// with a worse message; VALIDATE compiles out under NDEBUG. This
// matches gen_first_enforce and get_singleton_cmp_enforce, except the
// message goes straight to stderr -- log_error is a no-op in lean
// logging, and this message carries the only remedy.
//
// The counter is atomic because an id is minted on first use of a
// type, and two worlds on two threads can reach their first uses
// together. Relaxed is enough: the counter only has to be unique,
// while each type's function-local static already synchronises the
// threads asking for that same type.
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
