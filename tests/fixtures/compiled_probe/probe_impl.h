#pragma once


#include "probe.h"

namespace compiled_probe {

// Named detail: anonymous differs per TU.
namespace detail {

AH_DEF int add_impl(int a, int b) { return a + b; }

}

AH_DEF int add(int a, int b) { return detail::add_impl(a, b); }

AH_DEF int scale(int value, int factor) { return value * factor; }

AH_DEF int shared_value = 7;

AH_DEF Counter::Counter() = default;

AH_DEF Counter::~Counter() = default;

AH_DEF int Counter::bump() { return ++value; }

}
