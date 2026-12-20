// E2E Testing Framework for Afterhours
// ECS-native testing framework with input injection, script DSL, and UI
// assertions.
//
// Quick Start:
//   #include <afterhours/src/plugins/e2e_testing/e2e_testing.h>
//   using namespace afterhours::testing;
//
//   // Register handlers
//   register_all_handlers(system_manager);
//
//   // Or with UI plugin integration:
//   register_builtin_handlers(system_manager);
//   ui_commands::register_ui_commands<MyInputAction>(system_manager);
//   register_unknown_handler(system_manager);
//   register_cleanup(system_manager);
//
// Architecture:
//   input_injector  - Low-level synthetic key/mouse state
//   test_input      - High-level input queue with frame awareness
//   VisibleTextRegistry - Track rendered text for assertions
//   PendingE2ECommand   - ECS component for command dispatch
//   E2ERunner           - Script DSL parser that creates command entities
//
// Custom commands: Create systems that handle PendingE2ECommand
// Semantic actions: Use 'action WidgetLeft' instead of 'key LEFT' (via
// ui_commands.h)
//
// Optional perf commands are provided in perf_commands.h and are NOT
// auto-registered. Projects must explicitly:
//   1) configure perf_commands::set_provider(...)
//   2) call perf_commands::register_perf_commands(sm)
#pragma once

#include "runner_only.h"
#include "ui_overflow_command.h"

namespace afterhours {
namespace testing {

// Register built-in command handlers (type, click, key, wait, expect_text,
// assert_no_overflow, etc.). The script-only list plus the one command
// that walks the UI tree; runner_only.h is the same list without it.
inline void register_builtin_handlers(SystemManager &sm) {
  register_script_handlers(sm);
  sm.register_update_system(std::make_unique<HandleAssertNoOverflowCommand>());
}

// Register all handlers at once (builtins + unknown + cleanup)
inline void register_all_handlers(SystemManager &sm) {
  register_builtin_handlers(sm);
  register_unknown_handler(sm);
  register_cleanup(sm);
}

//=============================================================================
// REGISTRATION ORDER
//=============================================================================
//
// 1. register_builtin_handlers(sm)     - Built-in: type, click, key, wait, etc.
// 2. [your custom command handlers]    - App-specific commands
// 3. ui_commands::register_ui_commands<InputAction>(sm)  - If using UI plugin
// 4. register_unknown_handler(sm)      - Warns about unhandled commands
// 5. register_cleanup(sm)              - Cleanup (must be last)
//
// Or just: register_all_handlers(sm)   - If you don't need custom commands
//
// Several SystemManagers: fill one pack with the steps above and call
// register_shared_handlers(state_sm, pack) on each.
//
//=============================================================================
// UI PLUGIN INTEGRATION (optional)
//=============================================================================
//
// If using the UI plugin, include ui_commands.h separately:
//   #include <afterhours/src/plugins/e2e_testing/ui_commands.h>
//   ui_commands::register_ui_commands<MyInputAction>(sm);
//
// Semantic actions (preferred):  action WidgetLeft, hold WidgetLeft, release
// Component commands:  click_ui, click_button, toggle_checkbox, set_slider
// Raw key fallbacks:  tab, enter, escape, arrow

} // namespace testing
} // namespace afterhours
