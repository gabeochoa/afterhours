#include "panel.h"

namespace game {

ScreenState &settings_state() {
  static ScreenState state;
  return state;
}

std::unique_ptr<afterhours::SystemBase> make_settings() {
  return make_panel(settings_state(), 1, "settings", 340, 36,
                    {"Volume", "Brightness", "Controls", "Back"});
}

} // namespace game
