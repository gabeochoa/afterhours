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
    button(ctx, mk(column.ent(), 0),
           ComponentConfig{}
               .with_label("Sword")
               .with_size(ComponentSize{pixels(360), pixels(32)}));
    button(ctx, mk(column.ent(), 1),
           ComponentConfig{}
               .with_label("Shield")
               .with_size(ComponentSize{pixels(360), pixels(32)}));
    button(ctx, mk(column.ent(), 2),
           ComponentConfig{}
               .with_label("Potion")
               .with_size(ComponentSize{pixels(360), pixels(32)}));
    button(ctx, mk(column.ent(), 3),
           ComponentConfig{}
               .with_label("Key")
               .with_size(ComponentSize{pixels(360), pixels(32)}));
    state.last_button = button(ctx, mk(column.ent(), 4),
           ComponentConfig{}
               .with_label("Map")
               .with_size(ComponentSize{pixels(360), pixels(32)}))
                        .ent()
                        .id;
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
