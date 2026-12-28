#include "panel.h"
#include "screens.h"

std::unique_ptr<afterhours::SystemBase> game::make_menu() {
  return make_panel(2, "menu", 280, 48, {"New game", "Continue", "Quit"});
}
