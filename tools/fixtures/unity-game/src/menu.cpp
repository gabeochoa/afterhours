#include "panel.h"

namespace game {

ScreenState &menu_state() {
  static ScreenState state;
  return state;
}

std::unique_ptr<afterhours::SystemBase> make_menu() {
  return make_panel(menu_state(), 2, "menu", 280, 48,
                    {"New game", "Continue", "Quit"});
}

} // namespace game
