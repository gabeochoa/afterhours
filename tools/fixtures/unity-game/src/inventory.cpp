#include "screens.h"

#include <afterhours/src/plugins/ui.h>

namespace game {
namespace inventory_screen {

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

struct Inventory : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    ScreenState &state = inventory_state();
    state.frames++;
    auto column = div(ctx, mk(entity, 3),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(360), children()})
                          .with_flex_direction(FlexDirection::Column)
                          .with_gap(pixels(8))
                          .with_debug_name("inventory"));
    int i = 0;
    for (const char *label : {"Sword", "Shield", "Potion", "Key", "Map"})
      state.last_button = button(ctx, mk(column.ent(), i++),
          ComponentConfig{}.with_label(label)
              .with_size(ComponentSize{pixels(360), pixels(32)})).ent().id;
  }
};

} // namespace inventory_screen

ScreenState &inventory_state() {
  static ScreenState state;
  return state;
}

std::unique_ptr<afterhours::SystemBase> make_inventory() {
  return std::make_unique<inventory_screen::Inventory>();
}

} // namespace game
