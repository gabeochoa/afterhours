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

#include <memory>
#include <set>
#include <string>
#include <utility>

namespace afterhours {
namespace testing {

template <IsSystem S>
void register_before_builtins(SystemManager &sm, std::unique_ptr<S> sys) {
  sm.register_update_system(std::move(sys));
}

// Except assert_no_overflow (UI walk).
inline void register_script_handlers(SystemManager &sm) {
  sm.register_update_system(
      std::make_unique<HandleKeyReleaseSystem>()); // must release first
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
  shader_commands::register_shader_commands(sm);
  // Screenshot/reset need callbacks, separately.
}

template <IsSystem S>
void register_after_builtins(SystemManager &sm, std::unique_ptr<S> sys) {
  sm.register_update_system(std::move(sys));
}

// After custom handlers.
inline void register_unknown_handler(SystemManager &sm) {
  sm.register_update_system(std::make_unique<HandleUnknownCommand>());
}

inline void register_unknown_handler(SystemManager &sm,
                                     std::set<std::string> handled_elsewhere) {
  sm.register_update_system(
      std::make_unique<HandleUnknownCommand>(std::move(handled_elsewhere)));
}

// Call last.
inline void register_cleanup(SystemManager &sm) {
  sm.register_update_system(std::make_unique<E2ECommandCleanupSystem>());
}

// Custom handlers go between the calls.
inline void register_all_script_handlers(SystemManager &sm) {
  register_script_handlers(sm);
  register_unknown_handler(sm);
  register_cleanup(sm);
}

// pack must outlive the managers.
inline void register_shared_handlers(SystemManager &sm, SystemManager &pack) {
  sm.register_update_system([&pack](float dt) {
    pack.tick(EntityHelper::get_entities_for_mod(), dt);
  });
}

}
}
