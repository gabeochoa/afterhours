#include "panel.h"

namespace game {

ScreenState &hud_state() {
  static ScreenState state;
  return state;
}

std::unique_ptr<afterhours::SystemBase> make_hud() {
  return make_panel(hud_state(), 0, "hud", 300, 40,
                    {"Health", "Stamina", "Map"});
}

} // namespace game
