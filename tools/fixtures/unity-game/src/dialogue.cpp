#include "panel.h"

namespace game {

ScreenState &dialogue_state() {
  static ScreenState state;
  return state;
}

std::unique_ptr<afterhours::SystemBase> make_dialogue() {
  return make_panel(dialogue_state(), 5, "dialogue", 420, 44,
                    {"Ask about the road", "Trade", "Leave"});
}

} // namespace game
