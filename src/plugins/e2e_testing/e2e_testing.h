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
// That registers the commands, which is the easy half. Hosting a runner in
// a real app is the section below, and the worked version of it is
// examples/catalog/plugins/e2e_host_loop: a window, three widgets, and
// counter.e2e, which CI builds and runs headless. Copy that rather than
// reconstructing it from here.
//
// HOST LOOP
//
//   #define AFTER_HOURS_ENABLE_E2E_TESTING   // before any afterhours header
//   #include <afterhours/src/plugins/e2e_testing/app.h>
//   #include <afterhours/src/plugins/e2e_testing/ui_commands.h>
//
//   graphics::RunConfig config;   // init and frame exactly as the app has them
//   auto test = E2EApp::attach(config, argc, argv,
//                              [](SystemManager &handlers) {
//     ui_commands::register_ui_commands<MyInputAction>(handlers);
//   });
//   if (test)
//     test->screenshot_source = [] { return &graphics::get_render_texture(); };
//   graphics::run(config);
//   return test ? test->exit_code : 0;
//
// Run that binary plainly and it's the app. Run it with `--headless
// --test-script counter.e2e` and the same binary drives its own UI and exits
// non-zero when an assertion fails. attach() returns nullptr when the
// arguments don't ask for a script, and it leaves config exactly as it found
// it, which is why this is safe to ship. A script path that doesn't exist
// doesn't quietly open the game either: attach() records a failing exit code,
// keeps --headless, and quits during init.
//
// Five things are worth knowing, because each of them used to cost someone
// an evening.
//
//  1. AFTER_HOURS_ENABLE_E2E_TESTING is the switch, and it goes before the
//     first afterhours include. The input system compiles its injection
//     branches out without it, so a synthetic click goes to the real
//     platform and the script clicks nothing at all. Nothing warns you: the
//     script runs, the commands are consumed, and the assertions are the only
//     thing that notice.
//  2. The per-frame input reset isn't your job anymore. E2EApp::tick() calls
//     test_input::reset_frame() first, so a synthetic press can't stay pressed
//     and swallow the script's second click. That failure used to look like a
//     bug in the button. It only comes back if you drive E2ERunner directly,
//     in which case reset_frame() is yours to call once a frame.
//  3. Order still matters, and attach() gets it right for you. It ticks the
//     runner and the handlers ahead of config.frame, so input a script
//     injects this frame is read by the input and UI systems this frame,
//     rather than landing a frame late and racing the assertions. Inside the
//     handlers the order is the built-ins, then screenshot and reset, then
//     whatever your callback registered, then the unknown-command warning and
//     cleanup. A hand-written loop using E2EApp::create() has to preserve
//     the first half itself: tick the app before you run the game's systems.
//  4. Screen size comes from window_manager::ProvidesCurrentResolution.
//     ui::setup_with_resolution() registers it at the size the app really runs
//     at, so most apps already have it. Without it, percentage coordinates in
//     a script silently resolve against 1280x720, and `click 50% 50%` lands
//     somewhere nobody intended.
//  5. Let the app settle before the script starts touching it. Data loads
//     asynchronously in real apps, and `click_ui` on a widget that hasn't
//     appeared yet fails on the spot rather than waiting for it. Assertions
//     do retry, so the honest way to wait is to assert on the thing you're
//     waiting for: `wait_until 5 expect_text Count 0`. A fixed wait_frames
//     works right up until the load gets slower.
//
// Two smaller pieces complete the loop. screenshot_source says where
// `screenshot <name>` gets its pixels, and leaving it unset makes the command
// queue its name and write nothing, which looks exactly like a capture that
// worked. The exit code comes from cleanup, so return test->exit_code from
// main; a script that only prints its failures is one CI passes forever.
// Run scripted work headless, too. A windowed sokol run hands the process to
// NSApp, which never returns, so the exit code has nowhere to go even though
// cleanup still prints the results.
//
// The example is sokol because that's the RunConfig backend whose headless
// run creates an offscreen target and renders into it. Raylib's run() opens a
// window or does nothing, and it never sets up the render texture
// graphics::init() does, so a raylib app that wants a headless script should
// call graphics::init() with a headless Config itself and drive
// E2EApp::create(), tick() and post_render() from its own loop.
//
// Architecture:
//   input_injector  - Low-level synthetic key/mouse state
//   test_input      - High-level input queue with frame awareness
//   VisibleTextRegistry - Track rendered text for assertions
//   PendingE2ECommand   - ECS component for command dispatch
//   E2ERunner           - Script DSL parser that creates command entities
//   E2EApp (app.h)      - The host loop: arguments, handlers, fixed step,
//                         screenshots and the exit code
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
