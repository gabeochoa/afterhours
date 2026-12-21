#pragma once

// UI command registration. Included by ui_commands.h in header-only
// mode, and by src/lib/e2e_ui_commands.cpp in compiled mode.
//
// One body, and the point of moving it is everything it constructs:
// lite/47 took the action enum out of the command systems and left this
// core behind a typed shell, so the systems are instantiated where this
// function is. In the archive, a consumer parses the command headers
// and links the commands; in a header, every unit that registered them
// codegened the lot.

#include "ui_commands.h"

namespace afterhours {
namespace testing {
namespace ui_commands {
namespace detail {

AH_DEF void register_ui_commands_core(SystemManager &sm,
                                      UIContextPort context_port,
                                      HandleDumpUICommand::DumpFn dump_fn) {
  // Semantic actions (preferred - works with your InputAction enum)
  sm.register_update_system(
      std::make_unique<HandleActionCommand>(context_port));
  sm.register_update_system(
      std::make_unique<HandleHoldActionCommand>(context_port));
  sm.register_update_system(
      std::make_unique<HandleReleaseActionCommand>(context_port));

  // Component interactions (auto-find by name/text)
  sm.register_update_system(
      std::make_unique<HandleClickUICommand>());
  sm.register_update_system(
      std::make_unique<HandleRightClickUICommand>());
  sm.register_update_system(
      std::make_unique<HandleRightClickTextCommand>());
  sm.register_update_system(
      std::make_unique<HandleClickTextCommand>());
  sm.register_update_system(
      std::make_unique<HandleClickButtonCommand>());
  sm.register_update_system(
      std::make_unique<HandleFocusUICommand>(context_port));
  sm.register_update_system(
      std::make_unique<HandleToggleCheckboxCommand>());
  sm.register_update_system(
      std::make_unique<HandleSetSliderCommand>());
  sm.register_update_system(
      std::make_unique<HandleSelectDropdownCommand>());

  // Raw key fallbacks (for edge cases)
  sm.register_update_system(std::make_unique<HandleTabCommand>());
  sm.register_update_system(std::make_unique<HandleShiftTabCommand>());
  sm.register_update_system(std::make_unique<HandleShiftTabRelease>());
  sm.register_update_system(std::make_unique<HandleEnterCommand>());
  sm.register_update_system(std::make_unique<HandleEscapeCommand>());
  sm.register_update_system(std::make_unique<HandleArrowCommand>());

  // Assertions
  sm.register_update_system(
      std::make_unique<HandleExpectFocusedCommand>(context_port));
  sm.register_update_system(
      std::make_unique<HandleExpectCheckboxCommand>());
  sm.register_update_system(
      std::make_unique<HandleExpectSliderCommand>());
  sm.register_update_system(
      std::make_unique<HandleExpectAccessibleCommand>());
  sm.register_update_system(
      std::make_unique<HandleExpectInputTextCommand>());
  sm.register_update_system(
      std::make_unique<HandleExpectInputSelectionCommand>());
  sm.register_update_system(
      std::make_unique<HandleExpectSelectedTextCommand>());
  sm.register_update_system(
      std::make_unique<HandleExpectClipboardCommand>());
  sm.register_update_system(
      std::make_unique<HandleExpectNoFocusCommand>(context_port));
  sm.register_update_system(
      std::make_unique<HandleExpectHoveredCommand>(context_port));
  sm.register_update_system(
      std::make_unique<HandleClickLabelCommand>(context_port));
  sm.register_update_system(
      std::make_unique<HandleMultiClickUICommand>(2));
  sm.register_update_system(
      std::make_unique<HandleMultiClickUICommand>(3));
  sm.register_update_system(std::make_unique<HandlePointerUICommand>());

  // UI property assertions
  sm.register_update_system(std::make_unique<HandleAssertUICommand>());
  sm.register_update_system(std::make_unique<HandleAssertUITextCommand>());
  sm.register_update_system(std::make_unique<HandleExpectPointInCommand>());
  sm.register_update_system(std::make_unique<HandleExpectNoUICommand>());

  // Diagnostics
  sm.register_update_system(
      std::make_unique<HandleDumpFocusCommand>(context_port));
  sm.register_update_system(
      std::make_unique<HandleDumpUICommand>(std::move(dump_fn)));

  // Assertions over what was drawn. Registered here, in the function every
  // consumer already calls, because dump_ui shipped for months in a file
  // nobody registered and read as a typo when a script asked for it.
  capture::enable();
  sm.register_update_system(
      std::make_unique<draw_commands::HandleExpectDrawnCommand>());
  sm.register_update_system(
      std::make_unique<draw_commands::HandleExpectNotDrawnCommand>());
  sm.register_update_system(
      std::make_unique<draw_commands::HandleExpectDrawnAtCommand>());
  sm.register_update_system(
      std::make_unique<draw_commands::HandleDumpDrawsCommand>());
  sm.register_update_system(
      std::make_unique<draw_commands::HandleExpectDrawCallsBelowCommand>());
}

} // namespace detail
} // namespace ui_commands
} // namespace testing
} // namespace afterhours
