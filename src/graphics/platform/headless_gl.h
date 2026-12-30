#pragma once

#include "../../platform.h"

#include <concepts>

#include AH_PLATFORM_FILE(headless_gl)

namespace afterhours::graphics {

template <typename T>
concept HeadlessGLImpl = requires(T t) {
  { t.init(int{}, int{}) } -> std::same_as<bool>;
  { t.get_proc_address() } -> std::same_as<void *>;
  { t.make_current() } -> std::same_as<void>;
  { t.shutdown() } -> std::same_as<void>;
};
static_assert(HeadlessGLImpl<HeadlessGL>);

} // namespace afterhours::graphics
