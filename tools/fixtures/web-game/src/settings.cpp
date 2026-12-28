#include "panel.h"
#include "screens.h"

std::unique_ptr<afterhours::SystemBase> game::make_settings() {
  return make_panel(1, "settings", 340, 36, {"Volume", "Brightness", "Back"});
}
