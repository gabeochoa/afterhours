#include "screens.h"

#include <afterhours/src/plugins/ui.h>

namespace game {
namespace map_screen {

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

struct Map : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    ScreenState &state = map_state();
    state.frames++;
    auto column = div(ctx, mk(entity, 4),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(260), children()})
                          .with_flex_direction(FlexDirection::Column)
                          .with_gap(pixels(8))
                          .with_debug_name("map"));
    button(ctx, mk(column.ent(), 0),
           ComponentConfig{}
               .with_label("North")
               .with_size(ComponentSize{pixels(260), pixels(40)}));
    button(ctx, mk(column.ent(), 1),
           ComponentConfig{}
               .with_label("South")
               .with_size(ComponentSize{pixels(260), pixels(40)}));
    state.last_button = button(ctx, mk(column.ent(), 2),
           ComponentConfig{}
               .with_label("Camp")
               .with_size(ComponentSize{pixels(260), pixels(40)}))
                        .ent()
                        .id;
  }
};

} // namespace map_screen

ScreenState &map_state() {
  static ScreenState state;
  return state;
}

std::unique_ptr<afterhours::SystemBase> make_map() {
  return std::make_unique<map_screen::Map>();
}

} // namespace game
