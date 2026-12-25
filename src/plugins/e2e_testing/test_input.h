// E2E Testing Framework - High-level Input Queue
#pragma once

#include "../synthetic_input.h"
#include "input_injector.h"

namespace afterhours {
namespace testing {

namespace test_input = synthetic_input::queued;

inline bool is_e2e_running() { return test_input::detail::e2e_running; }

} // namespace testing
} // namespace afterhours
