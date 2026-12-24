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
// HOST LOOP: copy examples/catalog/plugins/e2e_host_loop.
//   #define AFTER_HOURS_ENABLE_E2E_TESTING  // before any afterhours header
//   auto test = E2EApp::attach(config, argc, argv, register packs);
//   if (test) test->screenshot_source = ...;
//   graphics::run(config); return test ? test->exit_code : 0;
// Traps: macro first; tick resets input (direct runner: yours); attach
// ticks before frame; register real resolution or % is 1280x720; wait via
// wait_until assertion, not fixed frames. Missing script fails headless.
// Headless scripted work (windowed sokol NSApp never returns); raylib
// headless needs own init+create/tick/post_render loop.
// Architecture:
//   input_injector  - Low-level synthetic key/mouse state
//   test_input      - High-level input queue with frame awareness
//   VisibleTextRegistry - Track rendered text for assertions
//   PendingE2ECommand   - ECS component for command dispatch
//   E2ERunner           - Script DSL parser that creates command entities
//   E2EApp (app.h)      - host loop, screenshots, exit code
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

#include "../key_codes.h"
#include "command_handlers.h"
#include "concepts.h"

#include "input_injector.h"
#include "pending_command.h"
#include "runner.h"
#include "shader_commands.h"
#include "test_input.h"
#include "visible_text.h"

namespace afterhours {
namespace testing {

// Register a system to run BEFORE built-in handlers (to override)
template <IsSystem S>
void register_before_builtins(SystemManager &sm, std::unique_ptr<S> sys) {
  sm.register_update_system(std::move(sys));
}

// Register built-in command handlers (type, click, key, wait, expect_text,
// etc.)
inline void register_builtin_handlers(SystemManager &sm) {
  sm.register_update_system(
      std::make_unique<HandleKeyReleaseSystem>()); // Must be first to release
                                                   // before new presses
  sm.register_update_system(std::make_unique<HandleTypeCommand>());
  sm.register_update_system(std::make_unique<HandleKeyCommand>());
  sm.register_update_system(std::make_unique<HandleHoldKeyCommand>());
  sm.register_update_system(std::make_unique<HandleClickCommand>());
  sm.register_update_system(std::make_unique<HandleRightClickCommand>());
  sm.register_update_system(std::make_unique<HandleMiddleClickCommand>());
  sm.register_update_system(std::make_unique<HandleMiddleDownCommand>());
  sm.register_update_system(std::make_unique<HandleMiddleUpCommand>());
  sm.register_update_system(std::make_unique<HandleRightDownCommand>());
  sm.register_update_system(std::make_unique<HandleRightUpCommand>());
  sm.register_update_system(std::make_unique<HandlePinchCommand>());
  sm.register_update_system(std::make_unique<HandleAnimationModeCommand>());
  sm.register_update_system(std::make_unique<HandleDoubleClickCommand>());
  sm.register_update_system(std::make_unique<HandleTripleClickCommand>());
  sm.register_update_system(std::make_unique<HandleDragCommand>());
  sm.register_update_system(std::make_unique<HandleMouseMoveCommand>());
  sm.register_update_system(std::make_unique<HandleMouseDownCommand>());
  sm.register_update_system(std::make_unique<HandleMouseUpCommand>());
  sm.register_update_system(std::make_unique<HandleScrollWheelCommand>());
  sm.register_update_system(std::make_unique<HandleGamepadConnectCommand>());
  sm.register_update_system(std::make_unique<HandleGamepadButtonCommand>());
  sm.register_update_system(std::make_unique<HandleGamepadAxisCommand>());
  sm.register_update_system(std::make_unique<HandleDragToCommand>());
  sm.register_update_system(std::make_unique<HandleWaitCommand>());
  sm.register_update_system(std::make_unique<HandleWaitFramesCommand>());
  sm.register_update_system(std::make_unique<HandleWaitWallCommand>());
  sm.register_update_system(std::make_unique<HandleExpectTextCommand>());
  sm.register_update_system(
      std::make_unique<HandleExpectTextInsensitiveCommand>());
  sm.register_update_system(std::make_unique<HandleExpectNoTextCommand>());
  sm.register_update_system(std::make_unique<HandleResizeCommand>());
  sm.register_update_system(std::make_unique<HandleResizeStepsCommand>());
  sm.register_update_system(std::make_unique<HandleWaitResizedCommand>());
  sm.register_update_system(
      std::make_unique<HandleExpectWindowSizeCommand>());
  sm.register_update_system(std::make_unique<HandleAssertNoOverflowCommand>());
  // expect_no_shader_failures / clear_shader_failures. The collector needs
  // no backend, so this costs a game nothing and a script can just ask.
  shader_commands::register_shader_commands(sm);
  // Note: screenshot and reset_test_state need callbacks, registered separately
}

// Register a system to run AFTER built-in handlers (to extend or add custom)
template <IsSystem S>
void register_after_builtins(SystemManager &sm, std::unique_ptr<S> sys) {
  sm.register_update_system(std::move(sys));
}

// Register unknown command warning (call after all your custom handlers)
inline void register_unknown_handler(SystemManager &sm) {
  sm.register_update_system(std::make_unique<HandleUnknownCommand>());
}

inline void register_unknown_handler(SystemManager &sm,
                                     std::set<std::string> handled_elsewhere) {
  sm.register_update_system(
      std::make_unique<HandleUnknownCommand>(std::move(handled_elsewhere)));
}

// Register cleanup system (call last - removes processed commands)
inline void register_cleanup(SystemManager &sm) {
  sm.register_update_system(std::make_unique<E2ECommandCleanupSystem>());
}

// Register all handlers at once (builtins + unknown + cleanup)
inline void register_all_handlers(SystemManager &sm) {
  register_builtin_handlers(sm);
  register_unknown_handler(sm);
  register_cleanup(sm);
}

// A command pack shared by several SystemManagers (menu, gameplay, pause...).
// Fill `pack` once with the usual register_* calls, then call this on each
// state's manager: that manager runs the pack's handlers, in order, as one of
// its update systems. Only the manager that ticks runs them, so each handler
// runs once a frame whichever state is active, and a command handled in every
// state is registered in one place. Because one pack sees every command,
// register_unknown_handler and register_cleanup can go at its end.
// `pack` must outlive the managers that run it.
inline void register_shared_handlers(SystemManager &sm, SystemManager &pack) {
  sm.register_update_system([&pack](float dt) {
    pack.tick(EntityHelper::get_entities_for_mod(), dt);
  });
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
