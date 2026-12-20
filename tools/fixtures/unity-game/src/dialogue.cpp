#include "screens.h"

#include <afterhours/src/plugins/ui.h>

namespace game {
namespace dialogue_screen {

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

struct Dialogue : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    ScreenState &state = dialogue_state();
    state.frames++;
    auto column = div(ctx, mk(entity, 5),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(420), children()})
                          .with_flex_direction(FlexDirection::Column)
                          .with_gap(pixels(8))
                          .with_debug_name("dialogue"));
    button(ctx, mk(column.ent(), 0),
           ComponentConfig{}
               .with_label("Ask about the road")
               .with_size(ComponentSize{pixels(420), pixels(44)}));
    button(ctx, mk(column.ent(), 1),
           ComponentConfig{}
               .with_label("Trade")
               .with_size(ComponentSize{pixels(420), pixels(44)}));
    state.last_button = button(ctx, mk(column.ent(), 2),
           ComponentConfig{}
               .with_label("Leave")
               .with_size(ComponentSize{pixels(420), pixels(44)}))
                        .ent()
                        .id;
  }
};

} // namespace dialogue_screen

ScreenState &dialogue_state() {
  static ScreenState state;
  return state;
}

std::unique_ptr<afterhours::SystemBase> make_dialogue() {
  return std::make_unique<dialogue_screen::Dialogue>();
}

} // namespace game
