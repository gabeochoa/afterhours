#include "panel.h"

namespace game {

ScreenState &inventory_state() {
  static ScreenState state;
  return state;
}

std::unique_ptr<afterhours::SystemBase> make_inventory() {
  return make_panel(inventory_state(), 3, "inventory", 360, 32,
                    {"Sword", "Shield", "Potion", "Key", "Map"});
}

} // namespace game
