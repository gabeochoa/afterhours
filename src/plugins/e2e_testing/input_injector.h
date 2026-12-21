// E2E Testing Framework - Low-level Input Injector
//
// The state itself lives in ../synthetic_input.h now (hanabi #172), below
// this harness, so a shipping binary can arm it at runtime without the e2e
// macro. This header keeps the harness's spelling of it.
#pragma once

#include "../synthetic_input.h"
#include "concepts.h"

namespace afterhours {
namespace testing {

namespace input_injector = synthetic_input::injector;

// Shared state for shift_tab command (needs to be accessible from both
// ui_commands.h and command_handlers.h)
namespace shift_tab_detail {
inline int release_countdown = 0;
inline void reset() { release_countdown = 0; }
} // namespace shift_tab_detail

} // namespace testing
} // namespace afterhours
