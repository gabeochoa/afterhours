#pragma once

#include "../input_system.h"

namespace afterhours {
namespace ui {

// The on/off switch every debug overlay has. It listens again 0.2s after each
// press, so one press can't flip it twice.
template <typename InputAction> struct DebugToggle {
  InputAction toggle_action;
  bool enabled = false;
  float enableCooldown = 0.f;
  float enableCooldownReset = 0.2f;

  bool update_toggle(float dt) {
    enableCooldown -= dt;

    if (enableCooldown < 0) {
      enableCooldown = enableCooldownReset;
      input::PossibleInputCollector inpc = input::get_input_collector();
      for (auto &actions_done : inpc.inputs()) {
        if (static_cast<InputAction>(actions_done.action) == toggle_action) {
          enabled = !enabled;
          break;
        }
      }
    }
    return enabled;
  }
};

} // namespace ui
} // namespace afterhours
