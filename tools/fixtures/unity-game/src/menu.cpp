#include "screens.h"

#include <afterhours/src/plugins/ui.h>

namespace game {
namespace menu_screen {

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

struct Menu : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    ScreenState &state = menu_state();
    state.frames++;
    auto column = div(ctx, mk(entity, 2),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(280), children()})
                          .with_flex_direction(FlexDirection::Column)
                          .with_gap(pixels(8))
                          .with_debug_name("menu"));
    int i = 0;
    for (const char *label : {"New game", "Continue", "Quit"})
      state.last_button = button(ctx, mk(column.ent(), i++),
          ComponentConfig{}.with_label(label)
              .with_size(ComponentSize{pixels(280), pixels(48)})).ent().id;
  }
};

} // namespace menu_screen

ScreenState &menu_state() {
  static ScreenState state;
  return state;
}

std::unique_ptr<afterhours::SystemBase> make_menu() {
  return std::make_unique<menu_screen::Menu>();
}

} // namespace game
