#pragma once

// Included by probe.h in header-only mode, and by exactly one library
// translation unit in compiled mode.

#include "probe.h"

namespace compiled_probe {

// Impl-only helpers get a named detail namespace of their own and AH_DEF,
// not an anonymous namespace or static: those are a different entity in
// every header-only translation unit that includes this file.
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
