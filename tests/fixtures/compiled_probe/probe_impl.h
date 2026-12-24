#pragma once

// Header-only via probe.h; compiled via exactly one library TU.

#include "probe.h"

namespace compiled_probe {

// Named detail + AH_DEF, not anonymous/static (different per TU).
namespace detail {

AH_DEF int add_impl(int a, int b) { return a + b; }

} // namespace detail

AH_DEF int add(int a, int b) { return detail::add_impl(a, b); }

AH_DEF int scale(int value, int factor) { return value * factor; }

AH_DEF int shared_value = 7;

AH_DEF Counter::Counter() = default;

AH_DEF Counter::~Counter() = default;

AH_DEF int Counter::bump() { return ++value; }

} // namespace compiled_probe
