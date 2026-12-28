#include "panel.h"

namespace game {

ScreenState &map_state() {
  static ScreenState state;
  return state;
}

std::unique_ptr<afterhours::SystemBase> make_map() {
  return make_panel(map_state(), 4, "map", 260, 40,
                    {"North", "South", "Camp"});
}

} // namespace game
