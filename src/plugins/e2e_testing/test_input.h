// E2E Testing Framework - High-level Input Queue
//
// The queue and reader wrappers live in ../synthetic_input.h now (hanabi
// #172), below this harness. test_input::detail::test_mode is the same flag
// synthetic_input::arm() sets, so a script and a shipping soak cannot put
// the readers in two modes at once.
#pragma once

#include "../synthetic_input.h"
#include "input_injector.h"

namespace afterhours {
namespace testing {

namespace test_input = synthetic_input::queued;

inline bool is_e2e_running() { return test_input::detail::e2e_running; }

} // namespace testing
} // namespace afterhours
