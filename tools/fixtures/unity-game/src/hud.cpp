#include "screens.h"

#include <afterhours/src/plugins/ui.h>

namespace game {
namespace hud_screen {

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

struct Hud : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    ScreenState &state = hud_state();
    state.frames++;
    auto column = div(ctx, mk(entity, 0),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(300), children()})
                          .with_flex_direction(FlexDirection::Column)
                          .with_gap(pixels(8))
                          .with_debug_name("hud"));
    button(ctx, mk(column.ent(), 0),
           ComponentConfig{}
               .with_label("Health")
               .with_size(ComponentSize{pixels(300), pixels(40)}));
    button(ctx, mk(column.ent(), 1),
           ComponentConfig{}
               .with_label("Stamina")
               .with_size(ComponentSize{pixels(300), pixels(40)}));
    state.last_button = button(ctx, mk(column.ent(), 2),
           ComponentConfig{}
               .with_label("Map")
               .with_size(ComponentSize{pixels(300), pixels(40)}))
                        .ent()
                        .id;
  }
};

} // namespace hud_screen

ScreenState &hud_state() {
  static ScreenState state;
  return state;
}

std::unique_ptr<afterhours::SystemBase> make_hud() {
  return std::make_unique<hud_screen::Hud>();
}

} // namespace game
