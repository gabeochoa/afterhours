#include "panel.h"
#include "screens.h"

std::unique_ptr<afterhours::SystemBase> game::make_hud() {
  return make_panel(0, "hud", 300, 40, {"Health", "Stamina", "Map"});
}
