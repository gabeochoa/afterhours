#pragma once

// E2E registration: ui_commands.h header-only, src/lib/e2e_ui_commands.cpp compiled.
#include "ui_commands.h"

namespace afterhours {
namespace testing {
namespace ui_commands {
namespace detail {

AH_DEF void register_ui_commands_core(SystemManager &sm,
                                      UIContextPort context_port,
                                      HandleDumpUICommand::DumpFn dump_fn) {
  sm.register_update_system(
      std::make_unique<HandleActionCommand>(context_port));
  sm.register_update_system(
      std::make_unique<HandleHoldActionCommand>(context_port));
  sm.register_update_system(
      std::make_unique<HandleReleaseActionCommand>(context_port));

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

  sm.register_update_system(std::make_unique<HandleTabCommand>());
  sm.register_update_system(std::make_unique<HandleShiftTabCommand>());
  sm.register_update_system(std::make_unique<HandleShiftTabRelease>());
  sm.register_update_system(std::make_unique<HandleEnterCommand>());
  sm.register_update_system(std::make_unique<HandleEscapeCommand>());
  sm.register_update_system(std::make_unique<HandleArrowCommand>());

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

  sm.register_update_system(std::make_unique<HandleAssertUICommand>());
  sm.register_update_system(std::make_unique<HandleAssertUITextCommand>());
  sm.register_update_system(std::make_unique<HandleExpectPointInCommand>());
  sm.register_update_system(std::make_unique<HandleExpectNoUICommand>());

  sm.register_update_system(
      std::make_unique<HandleDumpFocusCommand>(context_port));
  sm.register_update_system(
      std::make_unique<HandleDumpUICommand>(std::move(dump_fn)));

  // Registered here because dump_ui once shipped unregistered and read as a typo.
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
